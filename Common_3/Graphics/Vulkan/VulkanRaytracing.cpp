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

#include "../GraphicsConfig.h"

#ifdef VULKAN

#include "../../Utilities/Interfaces/ILog.h"

#include "../../Utilities/ThirdParty/OpenSource/bstrlib/bstrlib.h"
#include "../../Utilities/ThirdParty/OpenSource/Nothings/stb_ds.h"
#include "../../Utilities/Math/MathTypes.h"

// Renderer
#include "../Interfaces/IGraphics.h"
#include "../Interfaces/IRay.h"
#include "../../Resources/ResourceLoader/ThirdParty/OpenSource/tinyimageformat/tinyimageformat_apis.h"

#include "../../Utilities/Interfaces/IMemory.h"

extern VkAllocationCallbacks gVkAllocationCallbacks;

struct Raytracing
{
	Renderer*                                        pRenderer;
	VkPhysicalDeviceRayTracingPipelinePropertiesKHR  mRayTracingPipelineProperties;
};

struct AccelerationStructure
{
	Buffer*                              pASBuffer;
	uint64_t                             mASDeviceAddress;
	Buffer*                              pScratchBuffer;
	uint64_t                             mScratchBufferDeviceAddress;
	Buffer*                              pInstanceDescBuffer;
	VkAccelerationStructureGeometryKHR*  pGeometryDescs;
	uint32_t*                            pMaxPrimitiveCountPerGeometry;
	VkAccelerationStructureKHR           mAccelerationStructure;
	uint32_t                             mPrimitiveCount;
	uint32_t                             mDescCount;
	VkBuildAccelerationStructureFlagsKHR mFlags;
	VkAccelerationStructureTypeKHR       mType;
};

struct ShaderLocalData
{
	RootSignature*  pLocalRootSignature;
	DescriptorData* pRootData;
	uint32_t        mRootDataCount;
};

struct RaytracingShaderTable
{
	Pipeline*                       pPipeline;
	VkDeviceMemory                  mShaderTableMemory;
	void*                           pShaderTableMemoryMap; 
	VkBuffer                        pRaygenTableBuffer;
	VkStridedDeviceAddressRegionKHR mRaygenShaderEntry; 
	VkBuffer                        pMissTableBuffer;
	VkStridedDeviceAddressRegionKHR mMissShaderEntry;
	VkBuffer                        pHitGroupTableBuffer;
	VkStridedDeviceAddressRegionKHR mHitGroupShaderEntry;
	VkBuffer                        pCallableTableBuffer;
	VkStridedDeviceAddressRegionKHR mCallableShaderEntry;
	uint64_t                        mMaxEntrySize;
	uint64_t                        mMissRecordSize;
	uint64_t                        mHitGroupRecordSize;
	ShaderLocalData                 mRaygenLocalData;
	ShaderLocalData*				mHitMissLocalData;
};

DECLARE_RENDERER_FUNCTION(void, addBuffer, Renderer* pRenderer, const BufferDesc* pDesc, Buffer** pp_buffer)
DECLARE_RENDERER_FUNCTION(void, removeBuffer, Renderer* pRenderer, Buffer* pBuffer)

extern VkDeviceMemory get_vk_device_memory(Renderer* pRenderer, Buffer* pBuffer);
extern VkDeviceSize   get_vk_device_memory_offset(Renderer* pRenderer, Buffer* pBuffer);

extern uint32_t util_get_memory_type(
	uint32_t typeBits, const VkPhysicalDeviceMemoryProperties& memoryProperties, VkMemoryPropertyFlags properties,
	VkBool32* memTypeFound = nullptr);

static uint64_t GetBufferDeviceAddress(Renderer* pRenderer, Buffer* pBuffer)
{
	VkBufferDeviceAddressInfoKHR bufferDeviceAI = {};
	bufferDeviceAI.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO;
	bufferDeviceAI.buffer = pBuffer->mVk.pBuffer;
	return vkGetBufferDeviceAddressKHR(pRenderer->mVk.pDevice, &bufferDeviceAI);
}

static inline FORGE_CONSTEXPR VkAccelerationStructureTypeKHR ToVkASType(AccelerationStructureType type)
{
	return ACCELERATION_STRUCTURE_TYPE_BOTTOM == type ?
		VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR :
		VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR;
}

static inline FORGE_CONSTEXPR VkBuildAccelerationStructureFlagsKHR ToVkBuildASFlags(AccelerationStructureBuildFlags flags)
{
	VkBuildAccelerationStructureFlagsKHR ret = 0;
	if (flags & ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_COMPACTION)
		ret |= VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_COMPACTION_BIT_KHR;
	if (flags & ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_UPDATE)
		ret |= VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT_KHR;
	if (flags & ACCELERATION_STRUCTURE_BUILD_FLAG_MINIMIZE_MEMORY)
		ret |= VK_BUILD_ACCELERATION_STRUCTURE_LOW_MEMORY_BIT_KHR;
	if (flags & ACCELERATION_STRUCTURE_BUILD_FLAG_PERFORM_UPDATE)
		ret |= VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT_KHR;
	if (flags & ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_BUILD)
		ret |= VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT_KHR;
	if (flags & ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE)
		ret |= VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;

	return ret;
}

VkGeometryFlagsKHR util_to_vk_geometry_flags(AccelerationStructureGeometryFlags flags)
{
	VkGeometryFlagsKHR ret = 0;
	if (flags & ACCELERATION_STRUCTURE_GEOMETRY_FLAG_OPAQUE)
		ret |= VK_GEOMETRY_OPAQUE_BIT_KHR;
	if (flags & ACCELERATION_STRUCTURE_GEOMETRY_FLAG_NO_DUPLICATE_ANYHIT_INVOCATION)
		ret |= VK_GEOMETRY_NO_DUPLICATE_ANY_HIT_INVOCATION_BIT_KHR;

	return ret;
}

VkGeometryInstanceFlagsKHR util_to_vk_instance_flags(AccelerationStructureInstanceFlags flags)
{
	VkGeometryInstanceFlagsKHR ret = 0;
	if (flags & ACCELERATION_STRUCTURE_INSTANCE_FLAG_FORCE_OPAQUE)
		ret |= VK_GEOMETRY_INSTANCE_FORCE_OPAQUE_BIT_KHR;
	if (flags & ACCELERATION_STRUCTURE_INSTANCE_FLAG_FORCE_NON_OPAQUE)
		ret |= VK_GEOMETRY_INSTANCE_FORCE_NO_OPAQUE_BIT_KHR;
	if (flags & ACCELERATION_STRUCTURE_INSTANCE_FLAG_TRIANGLE_CULL_DISABLE)
		ret |= VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR;
	if (flags & ACCELERATION_STRUCTURE_INSTANCE_FLAG_TRIANGLE_FRONT_COUNTERCLOCKWISE)
		ret |= VK_GEOMETRY_INSTANCE_TRIANGLE_FRONT_COUNTERCLOCKWISE_BIT_KHR;

	return ret;
}

void util_build_acceleration_structure(
	VkCommandBuffer pCmd, uint64_t scratchBufferDeviceAddress, VkAccelerationStructureKHR pAccelerationStructure, 
	VkAccelerationStructureTypeKHR type, VkBuildAccelerationStructureFlagsKHR flags, const VkAccelerationStructureGeometryKHR* pGeometryDescs, 
	uint32_t geometriesCount, uint32_t primitiveCount)
{
	ASSERT(pCmd);


}

void util_calculate_max_shader_record_size(const char* const* pRecords, uint32_t shaderCount, uint64_t& maxShaderTableSize) {}

void util_fill_shader_identifiers(
	const char* const* pRecords, uint32_t shaderCount, uint64_t maxShaderTableSize, Pipeline* pTablePipeline, uint8_t* pBufferMap,
	Raytracing* pRaytracing, ShaderLocalData* mShaderLocalData, const uint8_t* shaderHandleStorage)
{
	uint32_t dstIndex = 0; 
	for (uint32_t idx = 0; idx < shaderCount; ++idx)
	{
		uint32_t      index = -1;
		const char* nameStr = pRecords[idx];
		ASSERT(nameStr != NULL);
		const char** it = pTablePipeline->mVk.ppShaderStageNames;
		const char* const* pEnd = pTablePipeline->mVk.ppShaderStageNames + pTablePipeline->mVk.mShaderStageCount;
		for (;it != pEnd; ++it)
		{
			if (strcmp(*it, nameStr) == 0)
				break;
		}
		if (it != pEnd)
		{
			index = (uint32_t)(it - pTablePipeline->mVk.ppShaderStageNames);
		}
		else
		{
			// This is allowed if we are provided with a hit group that has no shaders associated.
			// In all other cases this is an error.
			LOGF(
				LogLevel::eINFO, "Could not find shader name %s identifier. This is only valid if %s is a hit group with no shaders.",
				nameStr, nameStr);
			dstIndex += 1;
			continue;
		}

		uint64_t       currentPosition = maxShaderTableSize * dstIndex++;
		uint8_t*       dst = pBufferMap + currentPosition;
		size_t         handleSize = pRaytracing->mRayTracingPipelineProperties.shaderGroupHandleSize;
		const uint8_t* src = &shaderHandleStorage[index * handleSize];
		memcpy(dst, src, handleSize);
	}
}

bool vk_initRaytracing(Renderer* pRenderer, Raytracing** ppRaytracing) 
{
	ASSERT(pRenderer);
	ASSERT(ppRaytracing);

	if (!pRenderer->pGpu->mSettings.mRaytracingSupported)
	{
		return false;
	}

	Raytracing* pRaytracing = (Raytracing*)tf_calloc(1, sizeof(*pRaytracing));
	ASSERT(pRaytracing);

	// Get properties and features
	VkPhysicalDeviceRayTracingPipelinePropertiesKHR rayTracingPipelineProperties = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_PIPELINE_PROPERTIES_KHR };
	VkPhysicalDeviceProperties2KHR deviceProperties2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2_KHR, &rayTracingPipelineProperties };
	vkGetPhysicalDeviceProperties2KHR(pRenderer->pGpu->mVk.pGpu, &deviceProperties2);

	pRaytracing->pRenderer = pRenderer;
	pRaytracing->mRayTracingPipelineProperties = rayTracingPipelineProperties;

	*ppRaytracing = pRaytracing;
	return true;
}

void vk_removeRaytracing(Renderer* pRenderer, Raytracing* pRaytracing) 
{
	//Do nothing here because in case of Vulkan struct Raytracing contains
	//only shorthands
	tf_free(pRaytracing);
}

void vk_addAccelerationStructure(
	Raytracing* pRaytracing, const AccelerationStructureDesc* pDesc, AccelerationStructure** ppAccelerationStructure)
{
	ASSERT(pRaytracing);
	ASSERT(pRaytracing->pRenderer);
	ASSERT(pDesc);
	ASSERT(ppAccelerationStructure);

	Renderer* pRenderer = pRaytracing->pRenderer;

	size_t memSize = sizeof(AccelerationStructure);
	if (ACCELERATION_STRUCTURE_TYPE_BOTTOM == pDesc->mType)
	{
		memSize += pDesc->mBottom.mDescCount * sizeof(VkAccelerationStructureGeometryKHR);
		memSize += pDesc->mBottom.mDescCount * sizeof(uint32_t);
	}
	else
	{
		memSize += 1 * sizeof(VkAccelerationStructureGeometryKHR);
		memSize += 1 * sizeof(uint32_t);
	}

	AccelerationStructure* pAS = (AccelerationStructure*)tf_calloc(1, memSize);
	ASSERT(pAS);

	pAS->mFlags = ToVkBuildASFlags(pDesc->mFlags);
	pAS->mType = ToVkASType(pDesc->mType);
	pAS->pGeometryDescs = (VkAccelerationStructureGeometryKHR*)(pAS + 1);
	pAS->mPrimitiveCount = 0;
	// TODO these would ideally be freed as soon as the AS is built. Right now they stay alive until the AS is removed.
	pAS->pGeometryDescs = (VkAccelerationStructureGeometryKHR*)(pAS + 1);
	pAS->pMaxPrimitiveCountPerGeometry = (uint32_t*)(pAS->pGeometryDescs + pDesc->mBottom.mDescCount);

	VkDeviceSize scratchBufferSize = 0;

	if (ACCELERATION_STRUCTURE_TYPE_BOTTOM == pDesc->mType)
	{
		pAS->mDescCount = pDesc->mBottom.mDescCount;

		for (uint32_t j = 0; j < pAS->mDescCount; ++j)
		{
			AccelerationStructureGeometryDesc* pGeom = &pDesc->mBottom.pGeometryDescs[j];
			VkAccelerationStructureGeometryKHR* pGeometry = &pAS->pGeometryDescs[j];
			*pGeometry = VkAccelerationStructureGeometryKHR({});
			pGeometry->sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
			pGeometry->flags = util_to_vk_geometry_flags(pGeom->mFlags);
			pGeometry->geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR;
			pGeometry->geometry.triangles = VkAccelerationStructureGeometryTrianglesDataKHR{};
			pGeometry->geometry.triangles.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR;

			uint32_t primitiveCount = 0;

			if (pGeom->mIndexCount)
			{
				ASSERT(pGeom->pIndexBuffer);

				VkDeviceOrHostAddressConstKHR indexBufferDeviceAddress = {};
				indexBufferDeviceAddress.deviceAddress = GetBufferDeviceAddress(pRenderer, pGeom->pIndexBuffer) + pGeom->mIndexOffset;

				pGeometry->geometry.triangles.indexData = indexBufferDeviceAddress;
				pGeometry->geometry.triangles.indexType = (INDEX_TYPE_UINT16 == pGeom->mIndexType) ? VK_INDEX_TYPE_UINT16 : VK_INDEX_TYPE_UINT32;

				primitiveCount = pGeom->mIndexCount / 3;
			}
			else
			{
				pGeometry->geometry.triangles.indexData = VkDeviceOrHostAddressConstKHR{};
				pGeometry->geometry.triangles.indexType = VK_INDEX_TYPE_NONE_KHR;

				// read 3 vertices at a time.
				primitiveCount = pGeom->mVertexCount / 3;
			}


			ASSERT(pGeom->pVertexBuffer);
			ASSERT(pGeom->mVertexCount);
			ASSERT(primitiveCount);

			VkDeviceOrHostAddressConstKHR vertexBufferDeviceAddress = {};
			vertexBufferDeviceAddress.deviceAddress = GetBufferDeviceAddress(pRenderer, pGeom->pVertexBuffer) + pGeom->mVertexOffset;

			pGeometry->geometry.triangles.vertexData = vertexBufferDeviceAddress;
			pGeometry->geometry.triangles.maxVertex = pGeom->mVertexCount;
			pGeometry->geometry.triangles.vertexStride = pGeom->mVertexStride;
			pGeometry->geometry.triangles.vertexFormat = (VkFormat)TinyImageFormat_ToVkFormat(pGeom->mVertexFormat);

			pAS->mPrimitiveCount += primitiveCount;
			pAS->pMaxPrimitiveCountPerGeometry[j] = primitiveCount;
		}

		// Get size info
		VkAccelerationStructureBuildGeometryInfoKHR accelerationStructureBuildGeometryInfo = {};
		accelerationStructureBuildGeometryInfo.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR;
		accelerationStructureBuildGeometryInfo.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
		accelerationStructureBuildGeometryInfo.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
		accelerationStructureBuildGeometryInfo.flags = pAS->mFlags;
		accelerationStructureBuildGeometryInfo.geometryCount = pAS->mDescCount;
		accelerationStructureBuildGeometryInfo.pGeometries = pAS->pGeometryDescs;

		VkAccelerationStructureBuildSizesInfoKHR accelerationStructureBuildSizesInfo = {};
		accelerationStructureBuildSizesInfo.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR;
		vkGetAccelerationStructureBuildSizesKHR(
			pRenderer->mVk.pDevice,
			VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR,
			&accelerationStructureBuildGeometryInfo,
			pAS->pMaxPrimitiveCountPerGeometry,
			&accelerationStructureBuildSizesInfo);

		BufferDesc bufferDesc = {};
		bufferDesc.mDescriptors = DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE;
		bufferDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
		bufferDesc.mFlags = BUFFER_CREATION_FLAG_OWN_MEMORY_BIT | BUFFER_CREATION_FLAG_SHADER_DEVICE_ADDRESS | BUFFER_CREATION_FLAG_NO_DESCRIPTOR_VIEW_CREATION;
		bufferDesc.mStructStride = 0;
		bufferDesc.mFirstElement = 0;
		bufferDesc.mSize = accelerationStructureBuildSizesInfo.accelerationStructureSize;
		bufferDesc.mStartState = RESOURCE_STATE_GENERIC_READ;
		addBuffer(pRenderer, &bufferDesc, &pAS->pASBuffer);

		VkAccelerationStructureCreateInfoKHR accelerationStructureCreate_info = {};
		accelerationStructureCreate_info.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR;
		accelerationStructureCreate_info.buffer = pAS->pASBuffer->mVk.pBuffer;
		accelerationStructureCreate_info.size = accelerationStructureBuildSizesInfo.accelerationStructureSize;
		accelerationStructureCreate_info.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
		CHECK_VKRESULT(vkCreateAccelerationStructureKHR(pRenderer->mVk.pDevice, &accelerationStructureCreate_info, &gVkAllocationCallbacks, &pAS->mAccelerationStructure));

		VkAccelerationStructureDeviceAddressInfoKHR accelerationDeviceAddressInfo = {};
		accelerationDeviceAddressInfo.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR;
		accelerationDeviceAddressInfo.accelerationStructure = pAS->mAccelerationStructure;
		pAS->mASDeviceAddress = vkGetAccelerationStructureDeviceAddressKHR(pRenderer->mVk.pDevice, &accelerationDeviceAddressInfo);

		scratchBufferSize = accelerationStructureBuildSizesInfo.buildScratchSize;
	}
	else
	{
		// This naming is a bit confusing now, since on the TLAS, the blases are the primitives.
		pAS->mDescCount = 1;
		pAS->mPrimitiveCount = pDesc->mTop.mDescCount;
		pAS->pMaxPrimitiveCountPerGeometry[0] = pAS->mPrimitiveCount;
		/************************************************************************/
		/*  Construct buffer with instances descriptions                        */
		/************************************************************************/
		VkAccelerationStructureInstanceKHR* instanceDescs = NULL;
		arrsetlen(instanceDescs, pDesc->mTop.mDescCount);
		// Silence PVS
		if (!instanceDescs)
		{
			ASSERT(false);
			return;
		}

		for (uint32_t i = 0; i < pDesc->mTop.mDescCount; ++i)
		{
			AccelerationStructureInstanceDesc* pInst = &pDesc->mTop.pInstanceDescs[i];

			instanceDescs[i].accelerationStructureReference = pInst->pBottomAS->mASDeviceAddress;
			instanceDescs[i].flags = util_to_vk_instance_flags(pInst->mFlags);
			instanceDescs[i].instanceShaderBindingTableRecordOffset = pInst->mInstanceContributionToHitGroupIndex; // NOTE(Alex): Not sure about this...
			instanceDescs[i].instanceCustomIndex = pInst->mInstanceID;
			instanceDescs[i].mask = pInst->mInstanceMask;
			memcpy(&instanceDescs[i].transform.matrix, pInst->mTransform, sizeof(float[12]));
		}

		BufferDesc instanceDesc = {};
		instanceDesc.mFlags = BUFFER_CREATION_FLAG_PERSISTENT_MAP_BIT | BUFFER_CREATION_FLAG_SHADER_DEVICE_ADDRESS | BUFFER_CREATION_FLAG_ACCELERATION_STRUCTURE_BUILD_INPUT;
		instanceDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_CPU_TO_GPU;
		instanceDesc.mSize = arrlenu(instanceDescs) * sizeof(instanceDescs[0]);
		addBuffer(pRenderer, &instanceDesc, &pAS->pInstanceDescBuffer);
		memcpy(pAS->pInstanceDescBuffer->pCpuMappedAddress, instanceDescs, instanceDesc.mSize);
		arrfree(instanceDescs);

		VkDeviceOrHostAddressConstKHR instanceDataDeviceAddress = {};
		instanceDataDeviceAddress.deviceAddress = GetBufferDeviceAddress(pRenderer, pAS->pInstanceDescBuffer);

		VkAccelerationStructureGeometryKHR accelerationStructureGeometry = {};
		accelerationStructureGeometry.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
		accelerationStructureGeometry.geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR;
		accelerationStructureGeometry.flags = VK_GEOMETRY_OPAQUE_BIT_KHR;
		accelerationStructureGeometry.geometry.instances.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR;
		accelerationStructureGeometry.geometry.instances.arrayOfPointers = VK_FALSE;
		accelerationStructureGeometry.geometry.instances.data = instanceDataDeviceAddress;

		// Get size info
		VkAccelerationStructureBuildGeometryInfoKHR accelerationStructureBuildGeometryInfo = {};
		accelerationStructureBuildGeometryInfo.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR;
		accelerationStructureBuildGeometryInfo.type = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR;
		accelerationStructureBuildGeometryInfo.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;
		accelerationStructureBuildGeometryInfo.geometryCount = 1;
		accelerationStructureBuildGeometryInfo.pGeometries = &accelerationStructureGeometry;

		VkAccelerationStructureBuildSizesInfoKHR accelerationStructureBuildSizesInfo = {};
		accelerationStructureBuildSizesInfo.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR;
		vkGetAccelerationStructureBuildSizesKHR(
			pRenderer->mVk.pDevice,
			VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR,
			&accelerationStructureBuildGeometryInfo,
			&pAS->mPrimitiveCount,
			&accelerationStructureBuildSizesInfo);

		BufferDesc bufferDesc = {};
		bufferDesc.mDescriptors = DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE;
		bufferDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
		bufferDesc.mFlags = BUFFER_CREATION_FLAG_OWN_MEMORY_BIT | BUFFER_CREATION_FLAG_SHADER_DEVICE_ADDRESS | BUFFER_CREATION_FLAG_NO_DESCRIPTOR_VIEW_CREATION;
		bufferDesc.mStructStride = 0;
		bufferDesc.mFirstElement = 0;
		bufferDesc.mSize = accelerationStructureBuildSizesInfo.accelerationStructureSize;
		bufferDesc.mStartState = RESOURCE_STATE_GENERIC_READ;
		addBuffer(pRenderer, &bufferDesc, &pAS->pASBuffer);

		VkAccelerationStructureCreateInfoKHR accelerationStructureCreate_info = {};
		accelerationStructureCreate_info.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR;
		accelerationStructureCreate_info.buffer = pAS->pASBuffer->mVk.pBuffer;
		accelerationStructureCreate_info.size = accelerationStructureBuildSizesInfo.accelerationStructureSize;
		accelerationStructureCreate_info.type = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR;
		CHECK_VKRESULT(vkCreateAccelerationStructureKHR(pRenderer->mVk.pDevice, &accelerationStructureCreate_info, &gVkAllocationCallbacks, &pAS->mAccelerationStructure));

		VkAccelerationStructureDeviceAddressInfoKHR accelerationDeviceAddressInfo = {};
		accelerationDeviceAddressInfo.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR;
		accelerationDeviceAddressInfo.accelerationStructure = pAS->mAccelerationStructure;
		pAS->mASDeviceAddress = vkGetAccelerationStructureDeviceAddressKHR(pRenderer->mVk.pDevice, &accelerationDeviceAddressInfo);

		memcpy(pAS->pGeometryDescs, &accelerationStructureGeometry, sizeof(VkAccelerationStructureGeometryKHR));

		scratchBufferSize = accelerationStructureBuildSizesInfo.buildScratchSize;
	}

	// Create scratch buffer
	BufferDesc scratchBufferDesc = {};
	scratchBufferDesc.mDescriptors = DESCRIPTOR_TYPE_RW_BUFFER;
	scratchBufferDesc.mFlags = BUFFER_CREATION_FLAG_SHADER_DEVICE_ADDRESS | BUFFER_CREATION_FLAG_OWN_MEMORY_BIT;
	scratchBufferDesc.mSize = scratchBufferSize;
	scratchBufferDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
	addBuffer(pRenderer, &scratchBufferDesc, &pAS->pScratchBuffer);
	// Buffer device address
	pAS->mScratchBufferDeviceAddress = GetBufferDeviceAddress(pRenderer, pAS->pScratchBuffer);

	*ppAccelerationStructure = pAS;
}

void vk_cmdBuildAccelerationStructure(Cmd* pCmd, Raytracing* pRaytracing, RaytracingBuildASDesc* pDesc) 
{
	ASSERT(pDesc);

	AccelerationStructure* as = pDesc->pAccelerationStructure;

	VkAccelerationStructureBuildGeometryInfoKHR accelerationBuildGeometryInfo = {};
	accelerationBuildGeometryInfo.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR;
	accelerationBuildGeometryInfo.type = as->mType;
	accelerationBuildGeometryInfo.flags = as->mFlags;
	accelerationBuildGeometryInfo.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
	accelerationBuildGeometryInfo.dstAccelerationStructure = as->mAccelerationStructure;
	accelerationBuildGeometryInfo.geometryCount = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR == as->mType ? as->mDescCount : 1;
	accelerationBuildGeometryInfo.pGeometries = as->pGeometryDescs;
	accelerationBuildGeometryInfo.scratchData.deviceAddress = as->mScratchBufferDeviceAddress;

	VkAccelerationStructureBuildRangeInfoKHR* accelerationStructureBuildRangeInfos = (VkAccelerationStructureBuildRangeInfoKHR*)alloca(as->mDescCount * sizeof(VkAccelerationStructureBuildRangeInfoKHR));
	for (uint32_t i = 0; i < as->mDescCount; i++)
	{
		VkAccelerationStructureBuildRangeInfoKHR& accelerationStructureBuildRangeInfo = accelerationStructureBuildRangeInfos[i];
		accelerationStructureBuildRangeInfo = {};
		accelerationStructureBuildRangeInfo.primitiveCount = as->pMaxPrimitiveCountPerGeometry[i];
		accelerationStructureBuildRangeInfo.primitiveOffset = 0;
		accelerationStructureBuildRangeInfo.firstVertex = 0;
		accelerationStructureBuildRangeInfo.transformOffset = 0;
	}

	VkAccelerationStructureBuildRangeInfoKHR* accelerationBuildStructureRangeInfos[] = { accelerationStructureBuildRangeInfos };

	vkCmdBuildAccelerationStructuresKHR(pCmd->mVk.pCmdBuf, 1, &accelerationBuildGeometryInfo, accelerationBuildStructureRangeInfos);

	if (pDesc->mIssueRWBarrier)
	{
		BufferBarrier barrier = { as->pASBuffer, RESOURCE_STATE_ACCELERATION_STRUCTURE_WRITE, RESOURCE_STATE_ACCELERATION_STRUCTURE_READ };
		cmdResourceBarrier(pCmd, 1, &barrier, 0, NULL, 0, NULL);
	}
}

void vk_addRaytracingShaderTable(Raytracing* pRaytracing, const RaytracingShaderTableDesc* pDesc, RaytracingShaderTable** ppTable) 
{
	ASSERT(pRaytracing);
	ASSERT(pRaytracing->pRenderer);
	ASSERT(pDesc);
	ASSERT(pDesc->pPipeline);
	ASSERT(ppTable);

	Renderer* pRenderer = pRaytracing->pRenderer; 

	RaytracingShaderTable* pTable = (RaytracingShaderTable*)tf_calloc(1, sizeof(*pTable));
	ASSERT(pTable);

	pTable->pPipeline = pDesc->pPipeline;

	const uint32_t raygenCount = 1; 
	const uint32_t missCount = pDesc->mMissShaderCount;
	const uint32_t hitCount = pDesc->mHitGroupCount;
	uint64_t       maxShaderTableSize = 0;

	/************************************************************************/
	// Calculate max size for each element in the shader table
	/************************************************************************/

	util_calculate_max_shader_record_size(&pDesc->pRayGenShader, 1, maxShaderTableSize);
	util_calculate_max_shader_record_size(pDesc->pMissShaders, pDesc->mMissShaderCount, maxShaderTableSize);
	util_calculate_max_shader_record_size(pDesc->pHitGroups, pDesc->mHitGroupCount, maxShaderTableSize);

	/************************************************************************/
	// Align max size
	/************************************************************************/

	uint64_t baseAlignment = pRaytracing->mRayTracingPipelineProperties.shaderGroupBaseAlignment;
	const uint32_t groupHandleSize = pRaytracing->mRayTracingPipelineProperties.shaderGroupHandleSize;
	maxShaderTableSize = round_up_64(groupHandleSize + maxShaderTableSize, baseAlignment);
	pTable->mMaxEntrySize = maxShaderTableSize;

	/************************************************************************/
	// Create shader table buffers
	/************************************************************************/

	// NOTE: We allocate these buffers explicitly to ensure that shader table buffer device addresses
	// are properly aligned on AMD GPUs. 

	VkDevice device = pRenderer->mVk.pDevice;

	VkBufferUsageFlags usageFlags = VK_BUFFER_USAGE_SHADER_BINDING_TABLE_BIT_KHR | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
	VkMemoryPropertyFlags memoryFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;

	uint64_t raygenSize = maxShaderTableSize * raygenCount;
	uint64_t missSize = maxShaderTableSize * missCount;
	uint64_t hitSize = maxShaderTableSize * hitCount;

	VkBufferCreateInfo bufferCreate = {};
	bufferCreate.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
	bufferCreate.usage = usageFlags;
	bufferCreate.size = raygenSize;
	CHECK_VKRESULT(vkCreateBuffer(device, &bufferCreate, nullptr, &pTable->pRaygenTableBuffer));
	bufferCreate.size = missSize;
	CHECK_VKRESULT(vkCreateBuffer(device, &bufferCreate, nullptr, &pTable->pMissTableBuffer));
	bufferCreate.size = hitSize;
	CHECK_VKRESULT(vkCreateBuffer(device, &bufferCreate, nullptr, &pTable->pHitGroupTableBuffer));

	VkMemoryRequirements memReqs = {};
	vkGetBufferMemoryRequirements(device, pTable->pRaygenTableBuffer, &memReqs); 

	raygenSize = round_up_64(raygenSize, memReqs.alignment); 
	missSize = round_up_64(missSize, memReqs.alignment); 
	hitSize = round_up_64(hitSize, memReqs.alignment);
	uint64_t allocSize = raygenSize + missSize + hitSize;

	VkPhysicalDeviceMemoryProperties memProps = {};
	vkGetPhysicalDeviceMemoryProperties(pRenderer->pGpu->mVk.pGpu, &memProps);

	VkMemoryAllocateFlagsInfoKHR allocFlagsInfo = {};
	allocFlagsInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO;
	allocFlagsInfo.flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT_KHR;

	VkMemoryAllocateInfo memAlloc = {};
	memAlloc.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
	memAlloc.allocationSize = allocSize; 
	memAlloc.memoryTypeIndex = util_get_memory_type(memReqs.memoryTypeBits, memProps, memoryFlags);
	memAlloc.pNext = &allocFlagsInfo;
	CHECK_VKRESULT(vkAllocateMemory(device, &memAlloc, nullptr, &pTable->mShaderTableMemory));

	CHECK_VKRESULT(vkBindBufferMemory(device, pTable->pRaygenTableBuffer, pTable->mShaderTableMemory, 0));
	CHECK_VKRESULT(vkBindBufferMemory(device, pTable->pMissTableBuffer, pTable->mShaderTableMemory, raygenSize));
	CHECK_VKRESULT(vkBindBufferMemory(device, pTable->pHitGroupTableBuffer, pTable->mShaderTableMemory, raygenSize + missSize));

	VkBufferDeviceAddressInfoKHR bufferDeviceAI = {};
	bufferDeviceAI.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO;

	bufferDeviceAI.buffer = pTable->pRaygenTableBuffer;
	pTable->mRaygenShaderEntry.deviceAddress = vkGetBufferDeviceAddressKHR(device, &bufferDeviceAI);
	pTable->mRaygenShaderEntry.stride = pTable->mMaxEntrySize;
	pTable->mRaygenShaderEntry.size = raygenCount * pTable->mMaxEntrySize;
	ASSERT(pTable->mRaygenShaderEntry.deviceAddress % baseAlignment == 0);

	bufferDeviceAI.buffer = pTable->pMissTableBuffer;
	pTable->mMissShaderEntry.deviceAddress = vkGetBufferDeviceAddressKHR(device, &bufferDeviceAI);
	pTable->mMissShaderEntry.stride = pTable->mMaxEntrySize;
	pTable->mMissShaderEntry.size = missCount * pTable->mMaxEntrySize;
	ASSERT(pTable->mMissShaderEntry.deviceAddress % baseAlignment == 0);

	bufferDeviceAI.buffer = pTable->pHitGroupTableBuffer;
	pTable->mHitGroupShaderEntry.deviceAddress = vkGetBufferDeviceAddressKHR(device, &bufferDeviceAI);
	pTable->mHitGroupShaderEntry.stride = pTable->mMaxEntrySize;
	pTable->mHitGroupShaderEntry.size = hitCount * pTable->mMaxEntrySize;
	ASSERT(pTable->mHitGroupShaderEntry.deviceAddress % baseAlignment == 0);

	CHECK_VKRESULT(vkMapMemory(device, pTable->mShaderTableMemory, 0, allocSize, 0, &pTable->pShaderTableMemoryMap));

	// TODO: If a situation arises where callable shaders are needed, add buffers and implement properly here.
	pTable->mCallableShaderEntry.deviceAddress = 0; 
	pTable->mCallableShaderEntry.stride = 0; // pTable->mMaxEntrySize;
	pTable->mCallableShaderEntry.size = 0; // callableCount * pTable->mMaxEntrySize;

	/************************************************************************/
	// Copy shader identifiers into the buffer
	/************************************************************************/

	const uint32_t groupCount = 1 + pDesc->mMissShaderCount + pDesc->mHitGroupCount;
	uint8_t* shaderHandleStorage = (uint8_t*)tf_calloc(groupCount, sizeof(uint8_t) * groupHandleSize);

	uint8_t* pRaygenMap   = (uint8_t*)pTable->pShaderTableMemoryMap;
	uint8_t* pMissMap     = (uint8_t*)pTable->pShaderTableMemoryMap + raygenSize;
	uint8_t* pHitGroupMap = (uint8_t*)pTable->pShaderTableMemoryMap + raygenSize + missSize;

	vkGetRayTracingShaderGroupHandlesKHR(
		pRaytracing->pRenderer->mVk.pDevice, pDesc->pPipeline->mVk.pPipeline, 0, groupCount, groupHandleSize * groupCount,
		shaderHandleStorage);

	arrsetlen(pTable->mHitMissLocalData, pDesc->mMissShaderCount + pDesc->mHitGroupCount + 1);
	util_fill_shader_identifiers(
		&pDesc->pRayGenShader, 1, maxShaderTableSize, pTable->pPipeline, pRaygenMap, pRaytracing, pTable->mHitMissLocalData, shaderHandleStorage);

	pTable->mMissRecordSize = maxShaderTableSize * pDesc->mMissShaderCount;
	util_fill_shader_identifiers(
		pDesc->pMissShaders, pDesc->mMissShaderCount, maxShaderTableSize, pTable->pPipeline, pMissMap, pRaytracing, &pTable->mHitMissLocalData[1],
		shaderHandleStorage);

	pTable->mHitGroupRecordSize = maxShaderTableSize * pDesc->mHitGroupCount;
	util_fill_shader_identifiers(
		pDesc->pHitGroups, pDesc->mHitGroupCount, maxShaderTableSize, pTable->pPipeline, pHitGroupMap, pRaytracing,
		&pTable->mHitMissLocalData[1 + pDesc->mMissShaderCount], shaderHandleStorage);

	vkUnmapMemory(device, pTable->mShaderTableMemory);

	tf_free(shaderHandleStorage);

	*ppTable = pTable;
}

void vk_cmdDispatchRays(Cmd* pCmd, Raytracing* pRaytracing, const RaytracingDispatchDesc* pDesc) 
{
	RaytracingShaderTable* pTable = pDesc->pShaderTable;

	vkCmdTraceRaysKHR(
		pCmd->mVk.pCmdBuf,
		&pTable->mRaygenShaderEntry,
		&pTable->mMissShaderEntry,
		&pTable->mHitGroupShaderEntry,
		&pTable->mCallableShaderEntry,
		pDesc->mWidth,
		pDesc->mHeight,
		1
	);
}

void vk_removeAccelerationStructure(Raytracing* pRaytracing, AccelerationStructure* pAccelerationStructure) 
{
	ASSERT(pRaytracing);
	ASSERT(pAccelerationStructure);

	removeBuffer(pRaytracing->pRenderer, pAccelerationStructure->pASBuffer);
	if (VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR == pAccelerationStructure->mType)
	{
		removeBuffer(pRaytracing->pRenderer, pAccelerationStructure->pInstanceDescBuffer);
	}

	if (pAccelerationStructure->pScratchBuffer)
	{
		removeBuffer(pRaytracing->pRenderer, pAccelerationStructure->pScratchBuffer);
		pAccelerationStructure->pScratchBuffer = NULL;
	}

	vkDestroyAccelerationStructureKHR(
		pRaytracing->pRenderer->mVk.pDevice, pAccelerationStructure->mAccelerationStructure, &gVkAllocationCallbacks);

	tf_free(pAccelerationStructure);
}

void vk_removeAccelerationStructureScratch(Raytracing* pRaytracing, AccelerationStructure* pAccelerationStructure) 
{
	if (!pAccelerationStructure->pScratchBuffer)
	{
		return;
	}
	removeBuffer(pRaytracing->pRenderer, pAccelerationStructure->pScratchBuffer);
	pAccelerationStructure->pScratchBuffer = NULL;
}

void vk_removeRaytracingShaderTable(Raytracing* pRaytracing, RaytracingShaderTable* pTable) 
{
	ASSERT(pRaytracing);
	ASSERT(pTable);

	VkDevice device = pRaytracing->pRenderer->mVk.pDevice;

	vkDestroyBuffer(device, pTable->pRaygenTableBuffer, nullptr);
	vkDestroyBuffer(device, pTable->pMissTableBuffer, nullptr);
	vkDestroyBuffer(device, pTable->pHitGroupTableBuffer, nullptr);

	vkFreeMemory(device, pTable->mShaderTableMemory, nullptr); 

	arrfree(pTable->mHitMissLocalData);
	tf_free(pTable);
}

void vk_addRaytracingPipeline(const PipelineDesc* pMainDesc, Pipeline** ppPipeline) 
{
	const RaytracingPipelineDesc* pDesc = &pMainDesc->mRaytracingDesc;
	VkPipelineCache               psoCache = pMainDesc->pCache ? pMainDesc->pCache->mVk.pCache : VK_NULL_HANDLE;

	Pipeline* pResult = (Pipeline*)tf_calloc_memalign(1, alignof(Pipeline), sizeof(Pipeline));
	ASSERT(pResult);

	pResult->mVk.mType = PIPELINE_TYPE_RAYTRACING;
	VkPipelineShaderStageCreateInfo*		stages = NULL;
	VkRayTracingShaderGroupCreateInfoKHR*	groups = NULL;
	/************************************************************************/
	// Generate Stage Names
	/************************************************************************/
	arrsetcap(stages, 1 + pDesc->mMissShaderCount + pDesc->mHitGroupCount);
	arrsetcap(groups, 1 + pDesc->mMissShaderCount + pDesc->mHitGroupCount);
	pResult->mVk.mShaderStageCount = 0;
	pResult->mVk.ppShaderStageNames = (const char**)tf_calloc(1 + pDesc->mMissShaderCount + pDesc->mHitGroupCount * 3, sizeof(char*));

	//////////////////////////////////////////////////////////////////////////
	//1. Ray-gen shader
	{
		VkPipelineShaderStageCreateInfo stageCreateInfo = {};
		stageCreateInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
		stageCreateInfo.pNext = nullptr;
		stageCreateInfo.stage = VK_SHADER_STAGE_RAYGEN_BIT_KHR;
		stageCreateInfo.module = pDesc->pRayGenShader->mVk.pShaderModules[0];
		stageCreateInfo.pName = "main";
		stageCreateInfo.flags = 0;
		stageCreateInfo.pSpecializationInfo = pDesc->pRayGenShader->mVk.pSpecializationInfo;
		arrpush(stages, stageCreateInfo);

		pResult->mVk.ppShaderStageNames[pResult->mVk.mShaderStageCount] = pDesc->pRayGenShader->mVk.pEntryNames[0];
		pResult->mVk.mShaderStageCount += 1;

		VkRayTracingShaderGroupCreateInfoKHR groupInfo = {};
		groupInfo.sType = VK_STRUCTURE_TYPE_RAY_TRACING_SHADER_GROUP_CREATE_INFO_KHR;
		groupInfo.pNext = nullptr;
		groupInfo.type = VK_RAY_TRACING_SHADER_GROUP_TYPE_GENERAL_KHR;
		groupInfo.generalShader = (uint32_t)arrlen(stages) - 1;
		groupInfo.closestHitShader = VK_SHADER_UNUSED_KHR;
		groupInfo.anyHitShader = VK_SHADER_UNUSED_KHR;
		groupInfo.intersectionShader = VK_SHADER_UNUSED_KHR;
		arrpush(groups, groupInfo);
	}

	//////////////////////////////////////////////////////////////////////////
	//2. Miss shaders
	{
		VkPipelineShaderStageCreateInfo stageCreateInfo = {};
		stageCreateInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
		stageCreateInfo.pNext = nullptr;
		stageCreateInfo.stage = VK_SHADER_STAGE_MISS_BIT_KHR;
		stageCreateInfo.module = VK_NULL_HANDLE;
		stageCreateInfo.pName = "main";
		stageCreateInfo.flags = 0;

		VkRayTracingShaderGroupCreateInfoKHR groupInfo = {};
		groupInfo.sType = VK_STRUCTURE_TYPE_RAY_TRACING_SHADER_GROUP_CREATE_INFO_KHR;
		groupInfo.pNext = nullptr;
		groupInfo.type = VK_RAY_TRACING_SHADER_GROUP_TYPE_GENERAL_KHR;
		groupInfo.generalShader = VK_SHADER_UNUSED_KHR;
		groupInfo.closestHitShader = VK_SHADER_UNUSED_KHR;
		groupInfo.anyHitShader = VK_SHADER_UNUSED_KHR;
		groupInfo.intersectionShader = VK_SHADER_UNUSED_KHR;
		for (uint32_t i = 0; i < pDesc->mMissShaderCount; ++i)
		{
			stageCreateInfo.module = pDesc->ppMissShaders[i]->mVk.pShaderModules[0];
			stageCreateInfo.pSpecializationInfo = pDesc->ppMissShaders[i]->mVk.pSpecializationInfo;
			arrpush(stages, stageCreateInfo);

			pResult->mVk.ppShaderStageNames[pResult->mVk.mShaderStageCount] = pDesc->ppMissShaders[i]->mVk.pEntryNames[0];
			pResult->mVk.mShaderStageCount += 1;

			groupInfo.generalShader = (uint32_t)arrlen(stages) - 1;
			arrpush(groups, groupInfo);
		}
	}

	//////////////////////////////////////////////////////////////////////////
	//3. Hit group
	{
		VkPipelineShaderStageCreateInfo stageCreateInfo = {};
		stageCreateInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
		stageCreateInfo.pNext = nullptr;
		stageCreateInfo.stage = VK_SHADER_STAGE_FLAG_BITS_MAX_ENUM;
		stageCreateInfo.module = VK_NULL_HANDLE;
		stageCreateInfo.pName = "main";
		stageCreateInfo.flags = 0;

		VkRayTracingShaderGroupCreateInfoKHR groupInfo = {};
		groupInfo.sType = VK_STRUCTURE_TYPE_RAY_TRACING_SHADER_GROUP_CREATE_INFO_KHR;
		groupInfo.pNext = nullptr;
		groupInfo.type = VK_RAY_TRACING_SHADER_GROUP_TYPE_GENERAL_KHR;

		for (uint32_t i = 0; i < pDesc->mHitGroupCount; ++i)
		{
			groupInfo.generalShader = VK_SHADER_UNUSED_KHR;
			groupInfo.closestHitShader = VK_SHADER_UNUSED_KHR;
			groupInfo.anyHitShader = VK_SHADER_UNUSED_KHR;
			groupInfo.intersectionShader = VK_SHADER_UNUSED_KHR;

			if (pDesc->pHitGroups[i].pIntersectionShader)
			{
				stageCreateInfo.stage = VK_SHADER_STAGE_INTERSECTION_BIT_KHR;
				stageCreateInfo.module = pDesc->pHitGroups[i].pIntersectionShader->mVk.pShaderModules[0];
				stageCreateInfo.pSpecializationInfo = pDesc->pHitGroups[i].pIntersectionShader->mVk.pSpecializationInfo;
				arrpush(stages, stageCreateInfo);
				pResult->mVk.ppShaderStageNames[pResult->mVk.mShaderStageCount] = pDesc->pHitGroups[i].pHitGroupName;
				pResult->mVk.mShaderStageCount += 1;

				groupInfo.type = VK_RAY_TRACING_SHADER_GROUP_TYPE_PROCEDURAL_HIT_GROUP_KHR;
				groupInfo.intersectionShader = (uint32_t)arrlen(stages) - 1;
			}
			if (pDesc->pHitGroups[i].pAnyHitShader)
			{
				stageCreateInfo.stage = VK_SHADER_STAGE_ANY_HIT_BIT_KHR;
				stageCreateInfo.module = pDesc->pHitGroups[i].pAnyHitShader->mVk.pShaderModules[0];
				stageCreateInfo.pSpecializationInfo = pDesc->pHitGroups[i].pAnyHitShader->mVk.pSpecializationInfo;
				arrpush(stages, stageCreateInfo);
				pResult->mVk.ppShaderStageNames[pResult->mVk.mShaderStageCount] = pDesc->pHitGroups[i].pHitGroupName;
				pResult->mVk.mShaderStageCount += 1;

				groupInfo.type = VK_RAY_TRACING_SHADER_GROUP_TYPE_TRIANGLES_HIT_GROUP_KHR;
				groupInfo.anyHitShader = (uint32_t)arrlen(stages) - 1;
			}
			if (pDesc->pHitGroups[i].pClosestHitShader)
			{
				stageCreateInfo.stage = VK_SHADER_STAGE_CLOSEST_HIT_BIT_KHR;
				stageCreateInfo.module = pDesc->pHitGroups[i].pClosestHitShader->mVk.pShaderModules[0];
				stageCreateInfo.pSpecializationInfo = pDesc->pHitGroups[i].pClosestHitShader->mVk.pSpecializationInfo;
				arrpush(stages, stageCreateInfo);
				pResult->mVk.ppShaderStageNames[pResult->mVk.mShaderStageCount] = pDesc->pHitGroups[i].pHitGroupName;
				pResult->mVk.mShaderStageCount += 1;

				groupInfo.type = VK_RAY_TRACING_SHADER_GROUP_TYPE_TRIANGLES_HIT_GROUP_KHR;
				groupInfo.closestHitShader = (uint32_t)arrlen(stages) - 1;
			}
			arrpush(groups, groupInfo);
		}
	}
	/************************************************************************/
	// Create Pipeline
	/************************************************************************/

	uint32_t maxRecursionDepth = min(pDesc->mMaxTraceRecursionDepth, pDesc->pRaytracing->mRayTracingPipelineProperties.maxRayRecursionDepth);

	VkRayTracingPipelineCreateInfoKHR createInfo = {};
	createInfo.sType = VK_STRUCTURE_TYPE_RAY_TRACING_PIPELINE_CREATE_INFO_KHR;
	createInfo.flags = 0;    //VkPipelineCreateFlagBits
	createInfo.stageCount = (uint32_t)arrlen(stages);
	createInfo.pStages = stages;
	createInfo.groupCount = (uint32_t)arrlen(groups);    //ray-gen groups
	createInfo.pGroups = groups;
	createInfo.maxPipelineRayRecursionDepth = maxRecursionDepth;
	createInfo.layout = pDesc->pGlobalRootSignature->mVk.pPipelineLayout;
	createInfo.basePipelineHandle = VK_NULL_HANDLE;
	createInfo.basePipelineIndex = 0;

	CHECK_VKRESULT(vkCreateRayTracingPipelinesKHR(
		pDesc->pRaytracing->pRenderer->mVk.pDevice, VK_NULL_HANDLE, psoCache, 1, &createInfo, &gVkAllocationCallbacks,
		&pResult->mVk.pPipeline));

	arrfree(stages);
	arrfree(groups);

	*ppPipeline = pResult;
}

void vk_FillRaytracingDescriptorData(AccelerationStructure* ppAccelerationStructures, VkAccelerationStructureKHR* pOutHandle)
{
	*pOutHandle = ppAccelerationStructures->mAccelerationStructure;
}

void initVulkanRaytracingFunctions()
{
	initRaytracing = vk_initRaytracing;
	removeRaytracing = vk_removeRaytracing;
	addAccelerationStructure = vk_addAccelerationStructure;
	removeAccelerationStructure = vk_removeAccelerationStructure;
	removeAccelerationStructureScratch = vk_removeAccelerationStructureScratch;
	addRaytracingShaderTable = vk_addRaytracingShaderTable;
	removeRaytracingShaderTable = vk_removeRaytracingShaderTable;
	cmdBuildAccelerationStructure = vk_cmdBuildAccelerationStructure;
	cmdDispatchRays = vk_cmdDispatchRays;
}

#endif