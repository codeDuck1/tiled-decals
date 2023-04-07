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

#pragma once

#include "../Application/Config.h"
#include "Interfaces/IGraphics.h"

//Reads the gpu config and sets the preset level of all available gpu's
FORGE_API GPUPresetLevel getGPUPresetLevel(const char* vendorId, const char* modelId, const char* revId);

//Reads the graphics config and enables settings based on the available GPU settings
FORGE_API void setExtendedSettings(ExtendedSettings* pExtendedSettings, GPUSettings* pGpuSettings);

FORGE_API const char*    presetLevelToString(GPUPresetLevel preset);
FORGE_API GPUPresetLevel stringToPresetLevel(const char* presetLevel);

#define VENDOR_ID_NVIDIA 0x10DE
#define VENDOR_ID_AMD 0x1002
#define VENDOR_ID_AMD_1 0x1022
#define VENDOR_ID_INTEL 0x163C
#define VENDOR_ID_INTEL_1 0x8086
#define VENDOR_ID_INTEL_2 0x8087
#define VENDOR_ID_ARM 0x13b5
#define VENDOR_ID_QCOM 0x5143
#define VENDOR_ID_IMGTEC 0x1010
#define VENDOR_ID_SAMSUNG 0x144D

typedef enum GpuVendor
{
	GPU_VENDOR_NVIDIA,
	GPU_VENDOR_AMD,
	GPU_VENDOR_INTEL,
	GPU_VENDOR_ARM,
	GPU_VENDOR_QCOM,
	GPU_VENDOR_IMGTEC,
	GPU_VENDOR_SAMSUNG,
	GPU_VENDOR_UNKNOWN,
	GPU_VENDOR_COUNT,
} GpuVendor;

static inline uint32_t getVendorID(const char* vendor)
{
	if (!strcmp(vendor, "NVIDIA"))
	{
		return VENDOR_ID_NVIDIA;
	}
	if (!strcmp(vendor, "AMD"))
	{
		return VENDOR_ID_AMD;
	}
	if (!strcmp(vendor, "INTEL"))
	{
		return VENDOR_ID_INTEL;
	}
	if (!strcmp(vendor, "ARM"))
	{
		return VENDOR_ID_ARM;
	}
	if (!strcmp(vendor, "Qualcomm"))
	{
		return VENDOR_ID_QCOM;
	}
	if (!strcmp(vendor, "Imagination Technologies"))
	{
		return VENDOR_ID_IMGTEC;
	}
	if (!strcmp(vendor, "Samsung Electronics Co., Ltd."))
	{
		return VENDOR_ID_SAMSUNG;
	}

	return UINT32_MAX;
}

static inline FORGE_CONSTEXPR GpuVendor getGPUVendor(uint32_t vendorId)
{
	switch (vendorId)
	{
	case VENDOR_ID_NVIDIA:
		return GPU_VENDOR_NVIDIA;
	case VENDOR_ID_AMD:
	case VENDOR_ID_AMD_1:
		return GPU_VENDOR_AMD;
	case VENDOR_ID_INTEL:
	case VENDOR_ID_INTEL_1:
	case VENDOR_ID_INTEL_2:
		return GPU_VENDOR_INTEL;
	case VENDOR_ID_ARM:
		return GPU_VENDOR_ARM;
	case VENDOR_ID_QCOM:
		return GPU_VENDOR_QCOM;
	case VENDOR_ID_IMGTEC:
		return GPU_VENDOR_IMGTEC;
	case VENDOR_ID_SAMSUNG:
		return GPU_VENDOR_SAMSUNG;
	default:
		return GPU_VENDOR_UNKNOWN;
	}
}