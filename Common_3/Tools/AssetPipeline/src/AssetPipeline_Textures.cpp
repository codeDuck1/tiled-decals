/*
 * Copyright (c) 2017-2023 The Forge Interactive Inc.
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

#include "AssetPipeline.h"

#include "../../../OS/Interfaces/IOperatingSystem.h"
#include "../../../Utilities/Interfaces/IFileSystem.h"
#include "../../../Utilities/Interfaces/IToolFileSystem.h"
#include "../../../Utilities/Interfaces/ILog.h"

// Math
#include "../../../Utilities/ThirdParty/OpenSource/ModifiedSonyMath/vectormath.hpp"

#include "../../../Resources/ResourceLoader/ThirdParty/OpenSource/tinyimageformat/tinyimageformat_base.h"

#include "../../../Resources/ResourceLoader/TextureContainers.h"

// TinyImage
#include "../../../Resources/ResourceLoader/ThirdParty/OpenSource/tinyktx/tinyktx.h"
#include "../../../Resources/ResourceLoader/ThirdParty/OpenSource/tinydds/tinydds.h"

// ISPC texcomp
#include "../../ThirdParty/OpenSource/ISPCTextureCompressor/ispc_texcomp/ispc_texcomp.h"

// Nothings
#define STBI_NO_STDIO
#define STBI_ASSERT(x) ASSERT(x)
#define STBI_MALLOC(sz) tf_malloc(sz)
#define STBI_REALLOC(p,newsz) tf_realloc(p,newsz)
#define STBI_FREE(p) tf_free(p)
#define STB_IMAGE_IMPLEMENTATION
#include "../../../Utilities/ThirdParty/OpenSource/Nothings/stb_image.h"
#define STB_IMAGE_RESIZE_IMPLEMENTATION
#include "../../../Utilities/ThirdParty/OpenSource/Nothings/stb_image_resize.h"

#include "../../../Utilities/ThirdParty/OpenSource/Nothings/stb_ds.h"

#include "../../../Utilities/Interfaces/IMemory.h"    //NOTE: this should be the last include in a .cpp

#define IS_POWER_OF_TWO(x) ((x) != 0 && ((x) & ((x) - 1)) == 0)

const char* gExtensions[] = {
	"dds",
	"ktx"
#ifdef PROSPERO_GNF
	,"gnf"
#endif
#ifdef XBOX_SCARLETT_DDS
	,"dds"
#endif
};

TinyDDS_WriteCallbacks ddsWriteCallbacks
{
	[](void* user, char const* msg) { LOGF(eERROR, "%s", msg); },
	[](void* user, size_t size) { return tf_malloc(size); },
	[](void* user, void* memory) { tf_free(memory); },
	[](void* user, const void* buffer, size_t byteCount) { fsWriteToStream((FileStream*)user, buffer, (ssize_t)byteCount); }
};

TinyDDS_Callbacks ddsReadCallbacks
{
	[](void* user, char const* msg) { LOGF(eERROR, "%s", msg); },
	[](void* user, size_t size) { return tf_malloc(size); },
	[](void* user, void* memory) { tf_free(memory); },
	[](void* user, void* buffer, size_t byteCount) { return fsReadFromStream((FileStream*)user, buffer, (ssize_t)byteCount); },
	[](void* user, int64_t offset) { return fsSeekStream((FileStream*)user, SBO_START_OF_FILE, (ssize_t)offset); },
	[](void* user) { return (int64_t)fsGetStreamSeekPosition((FileStream*)user); }
};

TinyKtx_WriteCallbacks ktxWriteCallbacks
{
	[](void* user, char const* msg) { LOGF(eERROR, "%s", msg); },
	[](void* user, size_t size) { return tf_malloc(size); },
	[](void* user, void* memory) { tf_free(memory); },
	[](void* user, const void* buffer, size_t byteCount) { fsWriteToStream((FileStream*)user, buffer, (ssize_t)byteCount); }
};

TinyKtx_Callbacks ktxReadCallbacks
{
	[](void* user, char const* msg) { LOGF(eERROR, "%s", msg); },
	[](void* user, size_t size) { return tf_malloc(size); },
	[](void* user, void* memory) { tf_free(memory); },
	[](void* user, void* buffer, size_t byteCount) { return fsReadFromStream((FileStream*)user, buffer, (ssize_t)byteCount); },
	[](void* user, int64_t offset) { return fsSeekStream((FileStream*)user, SBO_START_OF_FILE, (ssize_t)offset); },
	[](void* user) { return (int64_t)fsGetStreamSeekPosition((FileStream*)user); }
};

typedef struct ASTCCompressTextureParams
{
	// ASTC block sizes
	uint32_t mBlockX = 4;
	uint32_t mBlockY = 4;
	uint32_t mBlockZ = 1;
} ASTCCompressTextureParams;

typedef struct CompressImageDescriptor
{
	ASTCCompressTextureParams mAstcParams;
	TextureCompression mCompression;
} CompressImageDescriptor;

uint8_t* ResizeImage(uint8_t* ppData, const uint32_t width, const uint32_t height, const uint32_t newWidth, const uint32_t newHeight, const uint32_t components, const uint32_t mip)
{
	uint8_t* pResizedImageData = (uint8_t*)tf_malloc(newWidth * newHeight * components);
	//stbir_resize_uint8(ppData, width, height, width * components, pResizedImageData, newWidth, newHeight, newWidth * components, components);
	stbir_resize_uint8_srgb_edgemode(ppData, width, height, width * components, pResizedImageData, newWidth, newHeight, newWidth * components, components, 1, 0, stbir_edge::STBIR_EDGE_CLAMP);
	LOGF(eINFO, "Resized image %ux%u -> %ux%u (%ux%u)", width, height, newWidth, newHeight, newWidth << mip, newHeight << mip);
	return pResizedImageData;
}

TinyImageFormat GetAstcFormat(uint32_t blockX, uint32_t blockY, bool isSrgb)
{
	switch (blockX)
	{
	case 4:
	{
		return isSrgb ? TinyImageFormat_ASTC_4x4_SRGB : TinyImageFormat_ASTC_4x4_UNORM;
	}
	case 5:
	{
		switch (blockY)
		{
		case 4:
			return isSrgb ? TinyImageFormat_ASTC_5x4_SRGB : TinyImageFormat_ASTC_5x4_UNORM;
		case 5:
			return isSrgb ? TinyImageFormat_ASTC_5x5_SRGB : TinyImageFormat_ASTC_5x5_UNORM;
		default:
			LOGF(eERROR, "Unsupported astc block size %ux%u", blockX, blockY);
			return TinyImageFormat_UNDEFINED;
		}
	}
	case 6:
		switch (blockY)
		{
		case 5:
			return isSrgb ? TinyImageFormat_ASTC_6x5_SRGB : TinyImageFormat_ASTC_6x5_UNORM;
		case 6:
			return isSrgb ? TinyImageFormat_ASTC_6x6_SRGB : TinyImageFormat_ASTC_6x6_UNORM;
		default:
			LOGF(eERROR, "Unsupported astc block size %ux%u", blockX, blockY);
			return TinyImageFormat_UNDEFINED;
		}
	case 8:
		switch (blockY)
		{
		case 5:
			return isSrgb ? TinyImageFormat_ASTC_8x5_SRGB : TinyImageFormat_ASTC_8x5_UNORM;
		case 6:
			return isSrgb ? TinyImageFormat_ASTC_8x6_SRGB : TinyImageFormat_ASTC_8x6_UNORM;
		case 8:
			return isSrgb ? TinyImageFormat_ASTC_8x8_SRGB : TinyImageFormat_ASTC_8x8_UNORM;
		default:
			LOGF(eERROR, "Unsupported astc block size %ux%u", blockX, blockY);
			return TinyImageFormat_UNDEFINED;
		}
	default:
		LOGF(eERROR, "Unsupported astc block size %ux%u", blockX, blockY);
		return TinyImageFormat_UNDEFINED;
	}
}

TinyImageFormat GetOutputTextureFormat(ProcessTexturesParams* pTexturesParams, TextureDesc* pDesc, ASTCCompressTextureParams* pAstcParams)
{
	const uint32_t channels = TinyImageFormat_ChannelCount(pDesc->mFormat);
	TinyImageFormat outFormat = TinyImageFormat_UNDEFINED;
	bool isSigned = TinyImageFormat_IsSigned(pDesc->mFormat);
	bool isSrgb = TinyImageFormat_IsSRGB(pDesc->mFormat);

	switch (pTexturesParams->mCompression)
	{
	case COMPRESSION_ASTC:
		outFormat = GetAstcFormat(pAstcParams->mBlockX, pAstcParams->mBlockY, isSrgb);
		break;
	case COMPRESSION_BC:
		switch (channels)
		{
		case 1: outFormat = isSigned ? TinyImageFormat_DXBC4_SNORM : TinyImageFormat_DXBC4_UNORM; break;
		default:
		{
			//TODO: handle DXBC formats
			//TinyImageFormat_DXBC1_RGB_SRGB
			//TinyImageFormat_DXBC1_RGBA_SRGB
			//TinyImageFormat_DXBC3_SRGB
			//TinyImageFormat_DXBC6H_SFLOAT
			//TinyImageFormat_DXBC7_SRGB
			outFormat = isSrgb ? TinyImageFormat_DXBC7_SRGB : TinyImageFormat_DXBC7_UNORM;
		}
		}
		break;
	default:
		outFormat = pDesc->mFormat;
		break;
	}

	return outFormat;
}

bool ASTCCompression(uint8_t* ppData[MAX_MIPLEVELS], uint8_t* ppOutCompressed[MAX_MIPLEVELS], uint32_t* pCompressedSize, CompressImageDescriptor* pDesc, TextureDesc* pTexDesc)
{
	ASSERT(ppData[0]);
	ASSERT(pDesc);
	ASSERT(pTexDesc->mWidth && pTexDesc->mHeight); // widht/height cannot be 0

	//TODO: variable block size for ISPC texture encoder (supports up to blocksize 8x8)
	const uint32_t blockSizeX = pDesc->mAstcParams.mBlockX;
	const uint32_t blockSizeY = pDesc->mAstcParams.mBlockY;
	const uint32_t blockSizeZ = pDesc->mAstcParams.mBlockZ;
	const uint32_t channels = TinyImageFormat_ChannelCount(pTexDesc->mFormat);
	ASSERT(channels >= 3); // ISPC astc compression requires atleast 3 channels

	// Get astc encoder settings
	astc_enc_settings astcEncSettings = {};
	if (channels > 3)
	{
		//TODO: differ between profiles
		GetProfile_astc_alpha_fast(&astcEncSettings, blockSizeX, blockSizeY);
		//GetProfile_astc_alpha_slow(&astcEncSettings, blockSizeX, blockSizeY);
	}
	else
	{
		GetProfile_astc_fast(&astcEncSettings, blockSizeX, blockSizeY);
	}

	// Store if texture mip 0 is padded and use that in the and for the texture descriptor
	uint32_t adjustedWidth = pTexDesc->mWidth;
	uint32_t adjustedHeight = pTexDesc->mHeight;

	for (uint32_t i = 0; i < pTexDesc->mMipLevels; ++i)
	{
		uint32_t width = max(1u, (pTexDesc->mWidth >> i));
		uint32_t height = max(1u, (pTexDesc->mHeight >> i));
		const uint32_t depth = max(1u, (pTexDesc->mDepth >> i));
		uint8_t* pData = NULL;

		bool padded = false;

		if (width % blockSizeX != 0 || height % blockSizeY != 0)
		{
			rgba_surface input;
			input.width = width;
			input.height = height;
			input.stride = width * channels;
			input.ptr = ppData[i];

			uint32_t resizedImageWidth = width % blockSizeX == 0 ? width : width + (blockSizeX - width % blockSizeX);
			uint32_t resizedImageHeight = height % blockSizeY == 0 ? height : height + (blockSizeY - height % blockSizeY);

			pData = (uint8_t*)tf_malloc(resizedImageWidth * resizedImageHeight * channels);
			rgba_surface input_padded;
			input_padded.width = resizedImageWidth;
			input_padded.height = resizedImageHeight;
			input_padded.stride = resizedImageWidth * channels;
			input_padded.ptr = pData;

			ReplicateBorders(&input_padded, &input, 0, 0, 32 /* or 64 */);

			width = resizedImageWidth;
			height = resizedImageHeight;
			padded = true;

			if (i == 0)
			{
				adjustedWidth = width;
				adjustedHeight = height;
			}
		}
		else
		{
			pData = ppData[i];
		}

		const uint32_t xblocks = (width + blockSizeX - 1) / blockSizeX;
		const uint32_t yblocks = (height + blockSizeY - 1) / blockSizeY;
		const uint32_t zblocks = (depth + blockSizeZ - 1) / blockSizeZ;
		const uint32_t bytesPerBlock = 16;

		pCompressedSize[i] = xblocks * yblocks * zblocks * bytesPerBlock;
		ppOutCompressed[i] = (uint8_t*)tf_malloc(pCompressedSize[i]);

		rgba_surface input;
		input.width = width;
		input.height = height;
		input.stride = width * channels;
		input.ptr = pData;

		CompressBlocksASTC(&input, ppOutCompressed[i], &astcEncSettings);

		if (padded)
		{
			tf_free(pData);
		}
	}

	// Set image size to padding size
	pTexDesc->mWidth = adjustedWidth;
	pTexDesc->mHeight = adjustedHeight;

	return true;
}

typedef void(*BCCompressionFunc)(const rgba_surface* src, uint8_t* dst);

#define DECLARE_COMPRESS_FUNCTION_BC6H(profile)                              \
void CompressBlocskBC6H_ ## profile(const rgba_surface* src, uint8_t* dst)   \
{                                                                            \
    bc6h_enc_settings settings;                                              \
    GetProfile_bc6h_##profile(&settings);                                    \
    CompressBlocksBC6H(src, dst, &settings);                                 \
}

DECLARE_COMPRESS_FUNCTION_BC6H(veryfast);
DECLARE_COMPRESS_FUNCTION_BC6H(fast);
DECLARE_COMPRESS_FUNCTION_BC6H(basic);
DECLARE_COMPRESS_FUNCTION_BC6H(slow);
DECLARE_COMPRESS_FUNCTION_BC6H(veryslow);

#define DECLARE_COMPRESS_FUNCTION_BC7(profile)                              \
void CompressBlocksBC7_##profile(const rgba_surface* src, uint8_t* dst)     \
{                                                                           \
    bc7_enc_settings settings;                                              \
    GetProfile_##profile(&settings);                                        \
    CompressBlocksBC7(src, dst, &settings);                                 \
}

DECLARE_COMPRESS_FUNCTION_BC7(ultrafast);
DECLARE_COMPRESS_FUNCTION_BC7(veryfast);
DECLARE_COMPRESS_FUNCTION_BC7(fast);
DECLARE_COMPRESS_FUNCTION_BC7(basic);
DECLARE_COMPRESS_FUNCTION_BC7(slow);
DECLARE_COMPRESS_FUNCTION_BC7(alpha_ultrafast);
DECLARE_COMPRESS_FUNCTION_BC7(alpha_veryfast);
DECLARE_COMPRESS_FUNCTION_BC7(alpha_fast);
DECLARE_COMPRESS_FUNCTION_BC7(alpha_basic);
DECLARE_COMPRESS_FUNCTION_BC7(alpha_slow);

bool BCCompression(uint8_t* ppData[MAX_MIPLEVELS], uint8_t* ppOutCompressed[MAX_MIPLEVELS], uint32_t* pCompressedSize, CompressImageDescriptor* pDesc, TextureDesc* pTexDesc)
{
	ASSERT(ppData[0]);
	ASSERT(pDesc);
	ASSERT(pTexDesc->mWidth && pTexDesc->mHeight); // widht/height cannot be 0

	BCCompressionFunc bcCompress = CompressBlocksBC7_alpha_fast;
	uint32_t bytesPerBlock = 16;

	uint32_t channels = TinyImageFormat_ChannelCount(pTexDesc->mFormat);
	switch (channels)
	{
	case 1: bcCompress = CompressBlocksBC4; bytesPerBlock = 8; break;
	case 2: LOGF(LogLevel::eWARNING, "Two channel input texture compression not yet supported!");  ASSERT(false); break;
	default:
		//TODO:
		// - selectable profiles
		// - alpha or non alpha (ignored)
		// - BC3 or BC1 if requested

		// For now use BC7 compression as default
		bcCompress = CompressBlocksBC7_alpha_fast;
		bytesPerBlock = 16;
	}

	const uint32_t blockSizeX = 4;
	const uint32_t blockSizeY = 4;
	const uint32_t blockSizeZ = 4;

	// Store if texture mip 0 is padded and use that in the and for the texture descriptor
	uint32_t adjustedWidth = pTexDesc->mWidth;
	uint32_t adjustedHeight = pTexDesc->mHeight;

	for (uint32_t i = 0; i < pTexDesc->mMipLevels; ++i)
	{
		uint32_t width = max(1u, (pTexDesc->mWidth >> i));
		uint32_t height = max(1u, (pTexDesc->mHeight >> i));
		const uint32_t depth = max(1u, (pTexDesc->mDepth >> i));
		uint8_t* pData = NULL;
		bool padded = false;

		if (width % blockSizeX != 0 || height % blockSizeY != 0)
		{
			rgba_surface input;
			input.width = width;
			input.height = height;
			input.stride = width * channels;
			input.ptr = ppData[i];

			uint32_t resizedImageWidth = width % blockSizeX == 0 ? width : width + (blockSizeX - width % blockSizeX);
			uint32_t resizedImageHeight = height % blockSizeY == 0 ? height : height + (blockSizeY - height % blockSizeY);

			pData = (uint8_t*)tf_malloc(resizedImageWidth*resizedImageHeight*channels);
			rgba_surface input_padded;
			input_padded.width = resizedImageWidth;
			input_padded.height = resizedImageHeight;
			input_padded.stride = resizedImageWidth * channels;
			input_padded.ptr = pData;

			ReplicateBorders(&input_padded, &input, 0, 0, 32 /* or 64 */);

			width = resizedImageWidth;
			height = resizedImageHeight;
			padded = true;
			pData = input_padded.ptr;

			if (i == 0)
			{
				adjustedWidth = width;
				adjustedHeight = height;
			}
		}
		else
		{
			pData = ppData[i];
		}

		const uint32_t xblocks = (width + blockSizeX - 1) / blockSizeX;
		const uint32_t yblocks = (height + blockSizeY - 1) / blockSizeY;
		const uint32_t zblocks = (depth + blockSizeZ - 1) / blockSizeZ;


		pCompressedSize[i] = xblocks * yblocks * zblocks * bytesPerBlock;
		ppOutCompressed[i] = (uint8_t*)tf_malloc(pCompressedSize[i]);


		rgba_surface input;
		input.width = width;
		input.height = height;
		input.stride = width * channels;
		input.ptr = pData;

		bcCompress(&input, ppOutCompressed[i]);

		if (padded)
		{
			tf_free(pData);
		}
	}

	// Set image size to padding size
	pTexDesc->mWidth = adjustedWidth;
	pTexDesc->mHeight = adjustedHeight;

	return true;
}

bool CompressImageData(uint8_t* ppData[MAX_MIPLEVELS], uint8_t* ppOutCompressed[MAX_MIPLEVELS], uint32_t* pCompressedSize, CompressImageDescriptor* pDesc, TextureDesc* pTextDesc)
{
	if (!ppData[0])
	{
		ppOutCompressed[0] = NULL;
		pCompressedSize[0] = 0;
		return false;
	}

	switch (pDesc->mCompression)
	{
		case COMPRESSION_ASTC:
			return ASTCCompression(ppData, ppOutCompressed, pCompressedSize, pDesc, pTextDesc);
		case COMPRESSION_BC:
			return BCCompression(ppData, ppOutCompressed, pCompressedSize, pDesc, pTextDesc);
		default:
			LOGF(eERROR, "Unknown compression!");
			return false;
	}
}

void ConvertToSrgb(uint8_t* ppData[MAX_MIPLEVELS], uint32_t* pImageDataSize, TextureDesc* pTextDesc)
{
	for (uint32_t mip = 0; mip < pTextDesc->mMipLevels; ++mip)
	{
		for (uint32_t i = 0; i < pImageDataSize[mip]; ++i)
		{
			float value = stbir__srgb_uchar_to_linear_float[ppData[mip][i]];
			ppData[mip][i] = stbir__linear_to_srgb_uchar(value);
		}
	}
}

void GenerateMipmaps(uint8_t* ppData[MAX_MIPLEVELS], uint32_t* pImageDataSize, TextureDesc* pTextDesc)
{
	uint32_t width = pTextDesc->mWidth;
	uint32_t height = pTextDesc->mHeight;
	uint32_t numLevels = max((uint32_t)log2(width), (uint32_t)log2(height)) + 1u;
	uint32_t channels = TinyImageFormat_ChannelCount(pTextDesc->mFormat);

	for (uint32_t i = 1; i < numLevels; ++i)
	{
		uint32_t prevWidth = max(width >> (i - 1u), 1u);
		uint32_t prevHeight = max(height >> (i - 1u), 1u);
		uint32_t mipWidth = max(width >> i, 1u);
		uint32_t mipHeight = max(height >> i, 1u);

		ppData[i] = (uint8_t*)tf_malloc(mipWidth * mipHeight * channels);
		pImageDataSize[i] = mipWidth * mipHeight * channels;

		uint8_t* inImageData = ppData[i - 1];
		uint8_t* outImageData = ppData[i];

		//TODO:
		// - different color spaces
		// - other filter options
		// - other clamping ways
		int result = stbir_resize_uint8_generic(inImageData, prevWidth, prevHeight, channels * prevWidth,
			outImageData, mipWidth, mipHeight, channels * mipWidth,
			channels, STBIR_ALPHA_CHANNEL_NONE,
			STBIR_FLAG_ALPHA_USES_COLORSPACE, STBIR_EDGE_CLAMP, STBIR_FILTER_DEFAULT,
			TinyImageFormat_IsSRGB(pTextDesc->mFormat) ? STBIR_COLORSPACE_SRGB : STBIR_COLORSPACE_LINEAR,
			nullptr);

		ASSERT(result == 1);
	}

	pTextDesc->mMipLevels = numLevels;

}

typedef struct TextureFoundData
{

} TextureFoundData;

void onTextureFound(ResourceDirectory resourceDir, const char* filename, void* pUserData)
{
	bstring** fileNames = (bstring**)pUserData;
	arrpush(*fileNames, bdynfromcstr(filename));
}

bool ProcessTextures(AssetPipelineParams* assetParams, ProcessTexturesParams* texturesParams)
{
	//TODO:
	// - Texture arrays
	// - Cubemaps
	// - HDR texture support

	bool error = false;

	// Get all image files
	bstring* inputImgFileNames = NULL;

	if (assetParams->mPathMode == PROCESS_MODE_FILE)
	{
		arrpush(inputImgFileNames, bdynfromcstr(assetParams->mInFilePath));
	}
	else
	{
		DirectorySearch(assetParams->mRDInput, NULL, texturesParams->mInExt, onTextureFound, (void*)&inputImgFileNames, assetParams->mPathMode == PROCESS_MODE_DIRECTORY_RECURSIVE);
	}

	uint32_t imgFileCount = (uint32_t)arrlenu(inputImgFileNames);

	for (uint32_t i = 0; i < imgFileCount; ++i)
	{
		bool isCompressedInput = false;

		TinyImageFormat outFormat = TinyImageFormat_UNDEFINED;

		TextureDesc textureDesc = {};
		uint8_t* pImageData[MAX_MIPLEVELS] = { NULL };
		uint32_t imageDataSize[MAX_MIPLEVELS] = { 0 };

		const char* inFileName = (char*)inputImgFileNames[i].data;

		char inExtension[FS_MAX_PATH] = { 0 };
		fsGetPathExtension(inFileName, inExtension);

		char outFileName[FS_MAX_PATH] = { 0 };

		if (assetParams->mOutSubdir)
		{
			char fileName[FS_MAX_PATH] = {};
			fsGetPathFileName(inFileName, fileName);

			strcat(fileName, ".tex");

			fsAppendPathComponent(assetParams->mOutSubdir, fileName, outFileName);
		}
		else
		{
			fsReplacePathExtension(inFileName, "tex", outFileName);
		}

		// If input file newer than output file redo compression
		if (!assetParams->mSettings.force && fsFileExist(assetParams->mRDOutput, outFileName))
		{
			time_t lastModified = fsGetLastModifiedTime(assetParams->mRDInput, inFileName);
			if (assetParams->mAdditionalModifiedTime != 0)
				lastModified = max(lastModified, assetParams->mAdditionalModifiedTime);

			time_t lastProcessed = fsGetLastModifiedTime(assetParams->mRDOutput, outFileName);

			if (lastModified < lastProcessed)
			{
				LOGF(eINFO, "Skipping %s", inFileName);
				continue;
			}
		}

		LOGF(eINFO, "Converting texture %s from .%s to .%s", inFileName, texturesParams->mInExt, "tex");

		// Read input file
		FileStream inFile = {};
		if (!fsOpenStreamFromPath(assetParams->mRDInput, inFileName, FileMode(FM_READ | FM_ALLOW_READ), &inFile))
		{
			LOGF(eERROR, "Could not open file '%s'.", inFileName);
			error = true;
			continue;
		}

		ssize_t inFileSize = fsGetStreamFileSize(&inFile);
		if (inFileSize > INT32_MAX)
		{
			LOGF(eWARNING, "File '%s' exceeds max handled filesize, size: %zi max: %i", inFileName, inFileSize, INT32_MAX);
			error = true;
		}

		/////////////////////////////////
		// Load raw image data
		////////////////////////////////

		uint8_t* pInFileData = nullptr;
		ssize_t inFileReadBytes = 0;

#ifdef PROSPERO_GNF
		if (texturesParams->mContainer == CONTAINER_GNF)
		{
			pInFileData = (uint8_t*)tf_malloc(inFileSize);
			inFileReadBytes = fsReadFromStream(&inFile, pInFileData, inFileSize);

			if (inFileSize != inFileReadBytes)
			{
				LOGF(eERROR, "Could not read all bytes from file '%s' %ul/%ul", inFileName, inFileReadBytes, inFileSize);
				error = true;
			}
		}
#endif

		if (STRCMP(inExtension, gExtensions[CONTAINER_KTX]))
		{
			TinyKtx_ContextHandle tinyKTXCtx = TinyKtx_CreateContext(&ktxReadCallbacks, (void*)&inFile);
			bool headerOkay = TinyKtx_ReadHeader(tinyKTXCtx);
			if (!headerOkay)
			{
				TinyKtx_DestroyContext(tinyKTXCtx);
				error = true;
				continue;
			}

			textureDesc.mWidth = TinyKtx_Width(tinyKTXCtx);
			textureDesc.mHeight = TinyKtx_Height(tinyKTXCtx);
			textureDesc.mDepth = max(1U, TinyKtx_Depth(tinyKTXCtx));
			textureDesc.mArraySize = max(1U, TinyKtx_ArraySlices(tinyKTXCtx));
			textureDesc.mMipLevels = max(1U, TinyKtx_NumberOfMipmaps(tinyKTXCtx));
			textureDesc.mFormat = TinyImageFormat_FromTinyKtxFormat(TinyKtx_GetFormat(tinyKTXCtx));
			textureDesc.mDescriptors = DESCRIPTOR_TYPE_TEXTURE;
			textureDesc.mSampleCount = SAMPLE_COUNT_1;

			if (textureDesc.mFormat == TinyImageFormat_UNDEFINED)
			{
				TinyKtx_DestroyContext(tinyKTXCtx);
				error = true;
				continue;
			}

			if (TinyKtx_IsCubemap(tinyKTXCtx))
			{
				textureDesc.mArraySize *= 6;
				textureDesc.mDescriptors |= DESCRIPTOR_TYPE_TEXTURE_CUBE;
			}

			isCompressedInput = TinyImageFormat_IsCompressed(textureDesc.mFormat);

#ifdef PROSPERO_GNF
			if (texturesParams->mContainer != CONTAINER_GNF)
			{
#endif
				for (uint32_t mip = 0; mip < textureDesc.mMipLevels; ++mip)
				{
					imageDataSize[mip] = TinyKtx_ImageSize(tinyKTXCtx, mip);
					pImageData[mip] = (uint8_t*)tf_malloc(imageDataSize[mip]);
					memcpy(pImageData[mip], (uint8_t*)TinyKtx_ImageRawData(tinyKTXCtx, mip), imageDataSize[mip]);
				}
#ifdef PROSPERO_GNF
			}
#endif

			TinyKtx_DestroyContext(tinyKTXCtx);
		}
		else if (STRCMP(inExtension, gExtensions[CONTAINER_DDS]))
		{
			TinyDDS_ContextHandle tinyDDSCtx = TinyDDS_CreateContext(&ddsReadCallbacks, (void*)&inFile);
			bool headerOkay = TinyDDS_ReadHeader(tinyDDSCtx);
			if (!headerOkay)
			{
				TinyDDS_DestroyContext(tinyDDSCtx);
				LOGF(eERROR, "Could not load dds texture information '%s'.", inFileName);
				error = true;
				continue;
			}

			textureDesc.mWidth = TinyDDS_Width(tinyDDSCtx);
			textureDesc.mHeight = TinyDDS_Height(tinyDDSCtx);
			textureDesc.mDepth = max(1U, TinyDDS_Depth(tinyDDSCtx));
			textureDesc.mArraySize = max(1U, TinyDDS_ArraySlices(tinyDDSCtx));
			textureDesc.mMipLevels = max(1U, TinyDDS_NumberOfMipmaps(tinyDDSCtx));
			textureDesc.mFormat = TinyImageFormat_FromTinyDDSFormat(TinyDDS_GetFormat(tinyDDSCtx));
			textureDesc.mDescriptors = DESCRIPTOR_TYPE_TEXTURE;
			textureDesc.mSampleCount = SAMPLE_COUNT_1;

			if (textureDesc.mFormat == TinyImageFormat_UNDEFINED)
			{
				TinyDDS_DestroyContext(tinyDDSCtx);
				error = true;
				continue;
			}

			if (TinyDDS_IsCubemap(tinyDDSCtx))
			{
				textureDesc.mArraySize *= 6;
				textureDesc.mDescriptors |= DESCRIPTOR_TYPE_TEXTURE_CUBE;
			}

			isCompressedInput = TinyImageFormat_IsCompressed(textureDesc.mFormat);

#ifdef PROSPERO_GNF
			if (texturesParams->mContainer != CONTAINER_GNF)
			{
#endif
				for (uint32_t mip = 0; mip < textureDesc.mMipLevels; ++mip)
				{
					imageDataSize[mip] = TinyDDS_ImageSize(tinyDDSCtx, mip);
					pImageData[mip] = (uint8_t*)tf_malloc(imageDataSize[mip]);
					memcpy(pImageData[mip], (uint8_t*)TinyDDS_ImageRawData(tinyDDSCtx, mip), imageDataSize[mip]);
				}
#ifdef PROSPERO_GNF
			}
#endif

			TinyDDS_DestroyContext(tinyDDSCtx);
		}
		else
		{
#ifdef PROSPERO_GNF
			if (!pInFileData)
			{
#endif
				pInFileData = (uint8_t*)tf_malloc(inFileSize);
				inFileReadBytes = fsReadFromStream(&inFile, pInFileData, inFileSize);

				if (inFileSize != inFileReadBytes)
				{
					LOGF(eERROR, "Could not read all bytes from file '%s' %zi/%zi", inFileName, inFileReadBytes, inFileSize);
					error = true;
				}
#ifdef PROSPERO_GNF
			}
#endif

			// TODO: Adjust output format based on HDR image or not
			// Check if input texture is a HDR image
			//if (pInFileData)
			//{
			//	isHdr = (stbi_is_hdr_from_memory(pInFileData, (int32_t)inFileSize) != 0);
			//}
			int32_t componentCount = 0;
			int32_t forceComponents = 0; // Optional to foce loading a certain amount of channels

			int32_t imageWidth = 0;
			int32_t imageHeight = 0;
			int32_t imageDepth = 1; //TODO: support loading 3D images stbi_image seems not to support this?
			stbi_info_from_memory(pInFileData, (int32_t)inFileSize, &imageWidth, &imageHeight, &componentCount);

			// TODO: Check which combinations needs forced channels
			if (texturesParams->mCompression != TextureCompression::COMPRESSION_NONE )
			{
				if (componentCount == 2 || componentCount == 3)
					forceComponents = 4;
			}
			else
			{
				// DDS container srgb only supports 4 components
				// KTX container with srgb doesn't support 3 components (at least gives some issues on Android)
				if (texturesParams->mConvertToSrgb)
				{
#ifdef PROSPERO_GNF
					if (texturesParams->mContainer != CONTAINER_GNF)
#endif
						forceComponents = 4;
				}
			}

#ifdef PROSPERO_GNF
			if (texturesParams->mContainer != CONTAINER_GNF)
			{
#endif
				pImageData[0] = stbi_load_from_memory(pInFileData, (int32_t)inFileSize, &imageWidth, &imageHeight, &componentCount, forceComponents);
				imageDataSize[0] = imageWidth * imageHeight * max(forceComponents, componentCount);
#ifdef PROSPERO_GNF
			}
#endif

			textureDesc.mWidth = imageWidth;
			textureDesc.mHeight = imageHeight;
			textureDesc.mDepth = imageDepth;

			textureDesc.mMipLevels = 1;
			textureDesc.mArraySize = 1;
			textureDesc.mDescriptors = DESCRIPTOR_TYPE_TEXTURE;

			switch (forceComponents ? forceComponents : componentCount)
			{
				case 1: textureDesc.mFormat = TinyImageFormat_R8_UNORM; break;
				case 2: textureDesc.mFormat = TinyImageFormat_R8G8_UNORM; break;
				case 3: textureDesc.mFormat = TinyImageFormat_R8G8B8_UNORM; break;
				case 4: textureDesc.mFormat = TinyImageFormat_R8G8B8A8_UNORM; break;

				default:
					LOGF(LogLevel::eERROR, "Unknown component count {%d} from input image {%s}", componentCount, inFileName);
			}


			// Release loaded input file data
			if (pInFileData)
			{
#ifdef PROSPERO_GNF
				if (texturesParams->mContainer != CONTAINER_GNF)
#endif
					tf_free(pInFileData);
			}
		}

#ifdef PROSPERO_GNF
		if (texturesParams->mContainer != CONTAINER_GNF)
#endif
			fsCloseStream(&inFile);

		/////////////////////////////////
		// Convert to srgb
		/////////////////////////////////
		if (texturesParams->mConvertToSrgb && !TinyImageFormat_IsSRGB(textureDesc.mFormat) && !isCompressedInput)
		{
			if (pImageData[0])
			{
				ConvertToSrgb(pImageData, imageDataSize, &textureDesc);
			}

			textureDesc.mFormat = TinyImageFormat_ToSRGB(textureDesc.mFormat);
		}

		/////////////////////////////////
		// Generate mipmaps
		/////////////////////////////////
		if (texturesParams->mGenerateMipmaps == MIPMAP_CUSTOM)
		{
			ASSERT(texturesParams->pGenerateMipmapsCallback && "MIPMAP_CUSTOM requires pGenerateMipmapsCallback to be set");
			if (pImageData[0])
			{
				uint32_t channels = TinyImageFormat_ChannelCount(textureDesc.mFormat);
				texturesParams->pGenerateMipmapsCallback(pImageData, imageDataSize, &textureDesc, channels, texturesParams->pCallbackUserData);
			}
		}

		if (texturesParams->mGenerateMipmaps == MIPMAP_DEFAULT && textureDesc.mMipLevels <= 1 && !isCompressedInput)
		{
			if (pImageData[0])
			{
				GenerateMipmaps(pImageData, imageDataSize, &textureDesc);
			}
		}

		/////////////////////////////////
		// Compress
		/////////////////////////////////
		CompressImageDescriptor compressDesc = {};

		if (isCompressedInput)
		{
			outFormat = textureDesc.mFormat;
			LOGF(eWARNING, "Input texture '%s' is already compressed {%s}, copy texture to destination", inFileName, TinyImageFormat_Name(outFormat));
		}
		else
		{
			outFormat = GetOutputTextureFormat(texturesParams, &textureDesc, &compressDesc.mAstcParams);
		}

		uint8_t* pCompressedData[MAX_MIPLEVELS] = { NULL };
		uint32_t compressedDataSize[MAX_MIPLEVELS] = { 0 };

#ifdef PROSPERO_GNF
		if (texturesParams->mContainer != CONTAINER_GNF)
		{
#endif
			if (!isCompressedInput && texturesParams->mCompression != TextureCompression::COMPRESSION_NONE)
			{
				// Process raw image data
				compressDesc.mCompression = texturesParams->mCompression;
				if (!CompressImageData(pImageData, pCompressedData, compressedDataSize, &compressDesc, &textureDesc))
				{
					LOGF(eERROR, "Failed to compress texture %s", inFileName);
					error = true;
				}

				// Free raw image data, can be released once image is compressed
				if (pImageData[0])
				{
					//Release image data
					for (uint32_t mip = 0; mip < textureDesc.mMipLevels; ++mip)
					{
						stbi_image_free(pImageData[mip]);
						pImageData[mip] = NULL;
					}
				}
			}
			else
			{
				//Set raw pImageData as out data
				for (uint32_t mip = 0; mip < textureDesc.mMipLevels; ++mip)
				{
					pCompressedData[mip] = pImageData[mip];
					compressedDataSize[mip] = imageDataSize[mip];
				}
			}
#ifdef PROSPERO_GNF
		}
#endif

		/////////////////////////////////
		// Write output
		/////////////////////////////////

		// Remove old file
		if (!error)
		{
			fsRemoveFile(assetParams->mRDOutput, outFileName);
		}

		//Make sure output folder exists
		{
			char assetPath[FS_MAX_PATH] = {};
			fsGetParentPath(outFileName, assetPath);
			fsCreateDirectory(assetParams->mRDOutput, assetPath, true);
		}

		FileStream outFile = {};
		if (!fsOpenStreamFromPath(assetParams->mRDOutput, outFileName, FM_WRITE, &outFile))
		{
			LOGF(eERROR, "Could not open file '%s' for write.", outFileName);
			error = true;
		}

		// Write .ktx file
		const bool isCubemap = (textureDesc.mDescriptors & DESCRIPTOR_TYPE_TEXTURE_CUBE) == DESCRIPTOR_TYPE_TEXTURE_CUBE;
		// Array size in the disk image needs to be 1 since we'll already multiply it by 6 when loading the texture in runtime
		const uint32_t arraySize = isCubemap ? textureDesc.mArraySize / 6 : textureDesc.mArraySize;
		if (texturesParams->mContainer == CONTAINER_KTX)
		{
			TinyKtx_Format outKtxFormat = TinyImageFormat_ToTinyKtxFormat(outFormat);
			if (!TinyKtx_WriteImage(&ktxWriteCallbacks, &outFile, textureDesc.mWidth, textureDesc.mHeight, textureDesc.mDepth, arraySize,
				textureDesc.mMipLevels, outKtxFormat, isCubemap, compressedDataSize, (const void**)pCompressedData))
			{
				LOGF(eERROR, "Couldn't create ktx file '%s' with format '%s'", outFileName, TinyImageFormat_Name(TinyImageFormat_FromTinyKtxFormat(outKtxFormat)));
				error = true;
			}
		}
		// Write .dds file
		else if (texturesParams->mContainer == CONTAINER_DDS)
		{
			TinyDDS_Format outDDSFormat = TinyImageFormat_ToTinyDDSFormat(outFormat);
			if (!TinyDDS_WriteImage(&ddsWriteCallbacks, &outFile, textureDesc.mWidth, textureDesc.mHeight, textureDesc.mDepth, arraySize,
				textureDesc.mMipLevels, outDDSFormat, isCubemap, false, compressedDataSize, (const void**)pCompressedData))
			{
				LOGF(eERROR, "Couldn't create dds file '%s' with format '%s'", outFileName, TinyImageFormat_Name(TinyImageFormat_FromTinyDDSFormat(outDDSFormat)));
				error = true;
			}
		}
#ifdef XBOX_SCARLETT_DDS
		else if (texturesParams->mContainer == CONTAINER_SCARLETT_DDS)
		{
			extern bool swizzleAndWriteDds(TinyDDS_WriteCallbacks const *callbacks,
											void *user,
											uint32_t width,
											uint32_t height,
											uint32_t depth,
											uint32_t slices,
											uint32_t mipmaplevels,
											TinyDDS_Format format,
											bool cubemap,
											uint32_t const *mipmapsizes,
											void const **mipmaps);

			TinyDDS_Format outDDSFormat = TinyImageFormat_ToTinyDDSFormat(outFormat);
			if (!swizzleAndWriteDds(&ddsWriteCallbacks, &outFile, textureDesc.mWidth, textureDesc.mHeight, textureDesc.mDepth, textureDesc.mArraySize,
				textureDesc.mMipLevels, outDDSFormat, isCubemap, compressedDataSize, (const void**)pCompressedData))
			{
				LOGF(eERROR, "Couldn't create Scarlett dds file '%s' with format '%s'", outFileName, TinyImageFormat_Name(TinyImageFormat_FromTinyDDSFormat(outDDSFormat)));
				error = true;
			}
		}
#endif
#ifdef PROSPERO_GNF
		else if (texturesParams->mContainer == CONTAINER_GNF)
		{
			extern bool writeGnfTexture(FileStream * outFile, uint8_t* pInFileData, uint32_t inFileSize, const char* inExt, TinyImageFormat outFormat, bool generateMips, uint32_t tilingQuality);

			if (!writeGnfTexture(&outFile, pInFileData, (uint32_t)inFileSize, texturesParams->mInExt, outFormat, texturesParams->mGenerateMipmaps, 1))
			{
				LOGF(eERROR, "Couldn't create gnf file '%s' with format '%s'", outFileName, outFormat);
				error = true;
			}

			tf_free(pInFileData);
			fsCloseStream(&inFile);
		}
#endif
		else
		{
			ASSERT(false && "No supported output extension");
		}

		// Close out file stream
		fsCloseStream(&outFile);

		if (pCompressedData[0])
		{
			for (size_t mip = 0; mip < textureDesc.mMipLevels; ++mip)
			{
				tf_free(pCompressedData[mip]);
				pCompressedData[mip] = NULL;
				compressedDataSize[mip] = 0;
			}
		}

		if (texturesParams->ppOutProcessedTextureData)
		{
			ProcessedTextureData outData = {};
			outData.mOutputFilePath = bdynfromcstr(outFileName);
			outData.mWidth = textureDesc.mWidth;
			outData.mHeight = textureDesc.mHeight;
			outData.mDepth = textureDesc.mDepth;
			outData.mArraySize = textureDesc.mArraySize;
			outData.mMipLevels = textureDesc.mMipLevels;
			outData.mFormat = (uint32_t)textureDesc.mFormat;
			arrpush(*texturesParams->ppOutProcessedTextureData, outData);
		}
	}

	if (inputImgFileNames)
	{
		for (uint32_t i = 0; i < imgFileCount; ++i)
		{
			bdestroy(&inputImgFileNames[i]);
		}

		arrfree(inputImgFileNames);
		inputImgFileNames = NULL;
	}

	return error;
}
