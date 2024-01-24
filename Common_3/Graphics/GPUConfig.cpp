/*
 * Copyright (c) 2017-2024 The Forge Interactive Inc.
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

#include "GPUConfig.h"
#include "../Utilities/Interfaces/IFileSystem.h"

#define VENDOR_ID_NVIDIA 0x10DE
#define VENDOR_ID_AMD 0x1002
#define VENDOR_ID_AMD_1 0x1022
#define VENDOR_ID_APPLE 0x106b
#define VENDOR_ID_INTEL 0x163C
#define VENDOR_ID_INTEL_1 0x8086
#define VENDOR_ID_INTEL_2 0x8087
#define VENDOR_ID_ARM 0x13b5
#define VENDOR_ID_QCOM 0x5143
#define VENDOR_ID_IMGTEC 0x1010
#define VENDOR_ID_SAMSUNG 0x144D

///////////////////////////////////////////////////////////
// HELPER DECLARATIONS
#define INVALID_OPTION  UINT_MAX
#define MAXIMUM_GPU_COMPARISON_CHOICES 256

extern uint32_t gPreferredGPUDeviceId;

typedef enum Field
{
	Invalid = -1,
	DeviceID,
	DirectXFeatureLevel,
	GpuPresetLevel,
	GraphicQueueSupported,
	IsHeadLess, // A Boolean value that indicates whether a GPU device does not have a connection to a display.
	MaxBoundTextures, // Vulkan - Max per-stage descriptor set sampled images; D3D12 - Max Shader Resource Views; Metal - Max Arg. Buffer Textures; PS, XBOX - UINT32_MAX
	RasterOrderViewSupport,
	RayTracingSupported,
	RayQuerySupported,
	TessellationSupport,
	VendorID,
	VRAM,
	WaveOpsSupport,
	MultiDrawIndirect,
	IndirectRootConstant,
	BuiltinDrawID,
	IndirectCommandBuffer,
	GeometryShaderSupported,
	HDRSupported,
	TimestampQueries,
	OcclusionQueries,
	PipelineStatsQueries,
	AllowBufferTextureInSameHeap,
	RayPipelineSupported,
	SoftwareVRSSupported,
	TessellationIndirectDrawSupported,
	CubeMapTextureArraySupported,
	AmdAsicFamily
} Field;

// ------ Interpreting Helpers ------ //
Field stringToField(const char* str);
const char* fieldToString(Field field);
uint64_t getFieldValue(Field, GPUSettings const*);
bool compare(const char* cmp, uint64_t, uint64_t);
bool compare(const char* cmp, const char*, const char*);
uint32_t getSettingIndex(const char* string, uint32_t numSettings, const char** gameSettingNames);

// -------- Parsing Helpers ------- //
char* stringToLower(char* str);
bool contains(char* str, const char* sub_str);
void fsReadFromStreamLine(FileStream* stream, char* pOutLine);
void tokenizeLine(const char* pLine, const char* pLineEnd, uint32_t numTokens, char** pTokens);
GPUPresetLevel getSinglePresetLevel(const char* line, const char* inVendorId, const char* inModelId, const char* inRevId);
bool parseConfigLine(
	const char* pLine,
	const char* pInVendorId,
	const char* pInModelId,
	const char* pInModelName,
	char pOutVendorId[MAX_GPU_VENDOR_STRING_LENGTH],
	char pOutModelId[MAX_GPU_VENDOR_STRING_LENGTH],
	char pOutRevisionId[MAX_GPU_VENDOR_STRING_LENGTH],
	char pOutModelName[MAX_GPU_VENDOR_STRING_LENGTH],
	GPUPresetLevel* pOutPresetLevel);
void parseExtendedConfigLine(const char* pLine, ExtendedSettings* pExtendedSettings, GPUSettings const* pGpuSettings);
void parseOption(uint32_t* pGameSetting, char* gameSettingValues, GPUSettings const*);
void parseRule(uint32_t* pGameSetting,char* pGameSettingConstraints, uint32_t gameSettingOverride, GPUSettings const*);
///////////////////////////////////////////////////////////

///////////////////////////////////////////////////////////
// CONFIG INTERFACE

GpuVendor getGPUVendor(uint32_t vendorId)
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
	case VENDOR_ID_APPLE:
		return GPU_VENDOR_APPLE;
	default:
		return GPU_VENDOR_UNKNOWN;
	}
}

// Naive parsing of vendor name, used for OpenGLES platform
GpuVendor getVendorID(const char* vendorName)
{
	char lowerCase[MAX_GPU_VENDOR_STRING_LENGTH];
	strcpy(lowerCase, vendorName);
	stringToLower(lowerCase);

	if (contains(lowerCase, "intel")) {
		return GPU_VENDOR_INTEL;
	}
	else if (contains(lowerCase, "nvidia")) {
		return GPU_VENDOR_NVIDIA;
	}
	else if (contains(lowerCase, "amd")) {
		return GPU_VENDOR_AMD;
	}
	else if (contains(lowerCase, "qualcomm"))
	{
		return GPU_VENDOR_QCOM;
	}
	else if (contains(lowerCase, "imagination technologies"))
	{
		return GPU_VENDOR_IMGTEC;
	}
	else if (contains(lowerCase, "samsung"))
	{
		return GPU_VENDOR_SAMSUNG;
	}
	else if (contains(lowerCase, "arm"))
	{
		return GPU_VENDOR_ARM;
	}
	else if (contains(lowerCase, "apple"))
	{
		return GPU_VENDOR_APPLE;
	}

	return GPU_VENDOR_UNKNOWN;
}

struct GPUComparisonRule
{
	Field field = Invalid;
	char comparator[3] = ""; // optional
	uint64_t comparatorValue = INVALID_OPTION;
};

struct GPUComparisonChoice
{
	GPUComparisonRule* gpuComparisonRules = NULL;
	uint32_t nbComparisonRules = 0;
};

void parseGPUSelectionRules(GPUComparisonChoice* pGpuComparisonChoices, uint32_t* pNbChoices)
{
	FileStream fh = {};
	if (!fsOpenStreamFromPath(RD_GPU_CONFIG, "gpu.cfg", FM_READ, &fh))
	{
		LOGF(LogLevel::eWARNING, "gpu.cfg could not be found, first gpu found set as active gpu.");
		return;
	}

	*pNbChoices = 0;
	char choiceAction[MAX_GPU_VENDOR_STRING_LENGTH];
	char choiceParameters[MAX_GPU_VENDOR_STRING_LENGTH];
	char currentLineStr[1024] = {};

	while (!fsStreamAtEnd(&fh))
	{
		fsReadFromStreamLine(&fh, currentLineStr);

		// read files until BEGIN_GPU_SELECTION
		size_t ruleLength = strcspn(currentLineStr, ";");
		if (strncmp(currentLineStr, "BEGIN_GPU_SELECTION", ruleLength) == 0)
		{
			while (!fsStreamAtEnd(&fh))
			{
				fsReadFromStreamLine(&fh, currentLineStr);
				const char* currentLine = currentLineStr;

				// skip comments or empty line
				ruleLength = strcspn(currentLine, "#");
				const char* pLineEnd = currentLine + ruleLength;
				while (currentLine != pLineEnd && isspace(*currentLine))
					++currentLine;
				if (currentLine == pLineEnd) continue;

				// parse selection rule
				ruleLength = strcspn(currentLine, ";");
				if (strncmp(currentLine, "CHOICE", ruleLength) == 0)
				{
					GPUComparisonChoice* currentChoice = &pGpuComparisonChoices[*pNbChoices];
					char* tokens[] = { choiceAction, choiceParameters };
					uint32_t numTokens = sizeof(tokens) / sizeof(tokens[0]);
					tokenizeLine(currentLine, pLineEnd, numTokens, tokens);
					char* rulesBegin = choiceParameters;
					char* rulesEnd = rulesBegin + strlen(choiceParameters);

					// parse comparison rules separated by ","
					while (rulesBegin < rulesEnd)
					{
						char* currentRule = rulesBegin;
						currentChoice->nbComparisonRules++;
						currentChoice->gpuComparisonRules = (GPUComparisonRule*)tf_realloc(currentChoice->gpuComparisonRules, currentChoice->nbComparisonRules * sizeof(GPUComparisonRule));
						GPUComparisonRule* currentComparionRule = &currentChoice->gpuComparisonRules[currentChoice->nbComparisonRules - 1];
						*currentComparionRule = {};

						//  read in the field name
						size_t optionLength = strcspn(currentRule, " <=>!,");
						ASSERT(optionLength < MAX_GPU_VENDOR_STRING_LENGTH - 1);
						char fieldName[MAX_GPU_VENDOR_STRING_LENGTH];
						strncpy(fieldName, currentRule, optionLength);
						fieldName[optionLength] = '\0';
							currentComparionRule->field = stringToField(stringToLower(fieldName));

						currentRule += optionLength;
						currentRule += strspn(currentRule, " ");
						optionLength = strspn(currentRule, "<=>!");
						//  read in the comparator
						if (optionLength > 0) {
							strncpy(currentComparionRule->comparator, currentRule, optionLength);

							currentRule += optionLength;
							currentRule += strspn(currentRule, " ");
							//  read in the value relative to the field
							char parsedValue[MAX_GPU_VENDOR_STRING_LENGTH];
							optionLength = strcspn(currentRule, ",");
							strncpy(parsedValue, currentRule, optionLength);
							parsedValue[optionLength] = '\0';
							// hack for preferred gpu
							if (strstr(parsedValue, "PreferredGPU") != 0) {
								currentComparionRule->comparatorValue = gPreferredGPUDeviceId;
							}
							else {
								int base = (currentComparionRule->field == VendorID || currentComparionRule->field == DeviceID) ? 16 : 10;
								currentComparionRule->comparatorValue = (uint64_t)strtoll(parsedValue, NULL, base);
							}

							currentRule += optionLength;
						}

						if (currentComparionRule->field == Invalid) {
							currentChoice->nbComparisonRules--;
							LOGF(eDEBUG, "Extended Config| GPU selection invalid Field name: '%s'.", fieldName);
						}

						// finish current rule
						currentRule += strspn(currentRule, " <=>!,");
						rulesBegin = currentRule;
					}
					(*pNbChoices)++;
				}

				// stop until END_GPU_SELECTION
				if (strncmp(currentLine, "END_GPU_SELECTION", ruleLength) == 0)
				{
					size_t fileSize = fh.pIO->GetFileSize(&fh);
					fh.pIO->Seek(&fh, SBO_START_OF_FILE, fileSize);
					break;
				}
			}
		}
	}

	// log current rules
	LOGF(eINFO, "GPU selection settings:");
	for (uint32_t choiceIndex = 0; choiceIndex < *pNbChoices; choiceIndex++)
	{
		char choiceStr[1024] = { '\0' };
		GPUComparisonChoice* currentGPUChoice = &pGpuComparisonChoices[choiceIndex];
		for (uint32_t ruleIndex = 0; ruleIndex < currentGPUChoice->nbComparisonRules; ruleIndex++)
		{
			char ruleStr[128] = { '\0' };
			GPUComparisonRule* currentRule = &currentGPUChoice->gpuComparisonRules[ruleIndex];
			if (currentRule->comparatorValue != INVALID_OPTION)
			{
				snprintf(ruleStr, 128, "%s %s %u", fieldToString(currentRule->field), currentRule->comparator, uint32_t(currentRule->comparatorValue));
			}
			else {
				snprintf(ruleStr, 128, "%s", fieldToString(currentRule->field));
			}
			if (ruleIndex > 0)
				strcat(choiceStr, " && ");
			strcat(choiceStr, ruleStr);
		}
		LOGF(eINFO, "    Rule: %s", choiceStr);
	}

	fsCloseStream(&fh);
}

uint32_t util_select_best_gpu(GPUSettings* availableSettings, uint32_t gpuCount)
{
	uint32_t gpuIndex = gpuCount > 0 ? 0 : UINT32_MAX;

	uint32_t nbChoices = 0;
	GPUComparisonChoice gpuComparisonChoices[MAXIMUM_GPU_COMPARISON_CHOICES];
	parseGPUSelectionRules(gpuComparisonChoices, &nbChoices);

	typedef bool (*DeviceBetterFn)(GPUSettings* testSettings, GPUSettings* refSettings, GPUComparisonChoice* choices, uint32_t nbChoices);
	DeviceBetterFn isDeviceBetterThan = [](GPUSettings* testSettings, GPUSettings* refSettings, GPUComparisonChoice* choices, uint32_t nbChoices) -> bool {

		for (uint32_t choiceIndex = 0; choiceIndex < nbChoices; choiceIndex++)
		{
			GPUComparisonChoice* currentGPUChoice = &choices[choiceIndex];
			for (uint32_t ruleIndex = 0; ruleIndex < currentGPUChoice->nbComparisonRules; ruleIndex++)
			{
				GPUComparisonRule* currentRule = &currentGPUChoice->gpuComparisonRules[ruleIndex];
				if (currentRule->field != Invalid)
				{
					bool refPass = true;
					bool testPass = true;
					uint64_t refValue = getFieldValue(currentRule->field, refSettings);
					uint64_t testValue = getFieldValue(currentRule->field, testSettings);
					if (refValue != INVALID_OPTION && testValue != INVALID_OPTION) {
						if (currentRule->comparatorValue != INVALID_OPTION) {
							refPass &= compare(currentRule->comparator, refValue, currentRule->comparatorValue);
							testPass &= compare(currentRule->comparator, testValue, currentRule->comparatorValue);
						}
						else {
							testPass &= testValue >= refValue;
							refPass &= refValue >= testValue;
						}
					}

					if (testPass != refPass) {
						// log rule selection
						GPUSettings* chosenSettings = testPass ? testSettings : refSettings;
						GPUSettings* nonChosenSettings = testPass ? refSettings : testSettings;
						uint64_t chosenValue = testPass ? testValue : refValue;
						uint64_t nonChosenValue = testPass ? refValue : testValue;
						LOGF(eINFO, "Choosing GPU: %s", chosenSettings->mGpuVendorPreset.mGpuName);
						if (currentRule->comparatorValue != INVALID_OPTION) {
							LOGF(eINFO, "%s::%s: %llu %s %llu return true", chosenSettings->mGpuVendorPreset.mGpuName, fieldToString(currentRule->field),
								chosenValue, currentRule->comparator, currentRule->comparatorValue);
							LOGF(eINFO, "%s::%s: %llu %s %llu return false", nonChosenSettings->mGpuVendorPreset.mGpuName, fieldToString(currentRule->field),
								nonChosenValue, currentRule->comparator, currentRule->comparatorValue);
						}
						else {
							LOGF(eINFO, "%s::%s: %llu >= %s::%s: %llu return true", chosenSettings->mGpuVendorPreset.mGpuName, fieldToString(currentRule->field), chosenValue,
																				  nonChosenSettings->mGpuVendorPreset.mGpuName, fieldToString(currentRule->field), nonChosenValue);
						}
						// return if test is better than ref
						return testPass && !refPass;
					}
				}
			}
		}

		return false;
	};

	// perform gpu selection based on gpu.cfg rules
	for (uint32_t i = 1; i < gpuCount; ++i)
	{
		if (isDeviceBetterThan(&availableSettings[i], &availableSettings[gpuIndex], gpuComparisonChoices, nbChoices))
		{
			gpuIndex = i;
		}
	}

	for (uint32_t i = 0; i < nbChoices; i++) {
		tf_free(gpuComparisonChoices[i].gpuComparisonRules);
	}

	// if there are no rules, we select the preffered gpu and avoid gpu chipset
	if (nbChoices == 0)
	{
		for (uint32_t i = 0; i < gpuCount; ++i)
		{
			if (availableSettings[i].mGpuVendorPreset.mGpuVendor != GPU_VENDOR_INTEL)
			{
				gpuIndex = i;
			}

			if (availableSettings[i].mGpuVendorPreset.mModelId == gPreferredGPUDeviceId)
			{
				gpuIndex = i;
				break;
			}
		}
	}

	if (!availableSettings[gpuIndex].mGraphicsQueueSupported)
	{
		gpuIndex = UINT32_MAX;
	}

	return gpuIndex;
}

//Reads the gpu config and sets the preset level of all available gpu's
GPUPresetLevel getGPUPresetLevel(uint32_t vendorId, uint32_t modelId, uint32_t revId)
{
	FileStream fh = {};
	if (!fsOpenStreamFromPath(RD_GPU_CONFIG, "gpu.data", FM_READ, &fh))
	{
		LOGF(LogLevel::eWARNING, "gpu.data could not be found, setting preset to Low as a default.");
		return GPU_PRESET_LOW;
	}

	GPUPresetLevel foundLevel = GPU_PRESET_LOW;

	char vendorIdStr[MAX_GPU_VENDOR_STRING_LENGTH];
	char modelIdStr[MAX_GPU_VENDOR_STRING_LENGTH];
	char revIdStr[MAX_GPU_VENDOR_STRING_LENGTH];
	snprintf(vendorIdStr, MAX_GPU_VENDOR_STRING_LENGTH, "%#x", vendorId);
	snprintf(modelIdStr, MAX_GPU_VENDOR_STRING_LENGTH, "%#x", modelId);
	snprintf(revIdStr, MAX_GPU_VENDOR_STRING_LENGTH, "%#x", revId);

	char gpuCfgString[1024] = {};
	while (!fsStreamAtEnd(&fh))
	{
		fsReadFromStreamLine(&fh, gpuCfgString);

		// excluse lines that are not related to GPU presets
		size_t length = strcspn(gpuCfgString, ";");
		if (strncmp(gpuCfgString, "OPT", length) == 0 || strncmp(gpuCfgString, "RULE", length) == 0)
			continue;

		GPUPresetLevel level = getSinglePresetLevel(gpuCfgString, vendorIdStr, modelIdStr, revIdStr);
		// Do something with the tok
		if (level != GPU_PRESET_NONE)
		{
			foundLevel = level;
			break;
		}
	}

	fsCloseStream(&fh);
	return foundLevel;
}

void setDefaultGPUSettings(GPUSettings* pGpuSettings)
{
	memset(pGpuSettings, 0, sizeof(GPUSettings));

	pGpuSettings->mSamplerAnisotropySupported = 1;
	pGpuSettings->mGraphicsQueueSupported = 1;
	pGpuSettings->mPrimitiveIdSupported = 1;
}

void setExtendedSettings(ExtendedSettings* pExtendedSettings, const GPUSettings* pGpuSettings)
{
	FileStream fh = {};
	if (!fsOpenStreamFromPath(RD_GPU_CONFIG, "gpu.cfg", FM_READ, &fh))
	{
	  LOGF(LogLevel::eWARNING, "gpu.cfg file could not be found, no settings loaded.");
	  return;
	}

	char configStr[1024] = {};
	while (!fsStreamAtEnd(&fh))
	{
	  fsReadFromStreamLine(&fh, configStr);
		// only parse lines that start with 'OPT' or 'RULE'
		size_t length = strcspn(configStr, ";");
		if (strncmp(configStr, "OPT", length) != 0 && strncmp(configStr, "RULE", length) != 0)
			continue;

		parseExtendedConfigLine(configStr, pExtendedSettings, pGpuSettings);
	}

	fsCloseStream(&fh);
}

const char* presetLevelToString(GPUPresetLevel preset)
{
	switch (preset)
	{
	case GPU_PRESET_NONE: return "";
	case GPU_PRESET_OFFICE: return "office";
	case GPU_PRESET_LOW: return "low";
	case GPU_PRESET_MEDIUM: return "medium";
	case GPU_PRESET_HIGH: return "high";
	case GPU_PRESET_ULTRA: return "ultra";
	default: return NULL;
	}
}

GPUPresetLevel stringToPresetLevel(const char* presetLevel)
{
	if (!stricmp(presetLevel, "office"))
		return GPU_PRESET_OFFICE;
	if (!stricmp(presetLevel, "low"))
		return GPU_PRESET_LOW;
	if (!stricmp(presetLevel, "medium"))
		return GPU_PRESET_MEDIUM;
	if (!stricmp(presetLevel, "high"))
		return GPU_PRESET_HIGH;
	if (!stricmp(presetLevel, "ultra"))
		return GPU_PRESET_ULTRA;

	return GPU_PRESET_NONE;
}
///////////////////////////////////////////////////////////
///////////////////////////////////////////////////////////
// HELPER DEFINITIONS


// --- Interpreting Helpers --- //
Field stringToField(const char* str)
{
	if (strcmp(str, "deviceid") == 0)							return Field::DeviceID;
	if (strcmp(str, "directxfeaturelevel") == 0)				return Field::DirectXFeatureLevel;
	if (strcmp(str, "gpupresetlevel") == 0)						return Field::GpuPresetLevel;
	if (strcmp(str, "graphicqueuesupported") == 0)				return Field::GraphicQueueSupported;
	if (strcmp(str, "isheadless") == 0)							return Field::IsHeadLess;
	if (strcmp(str, "maxboundtextures") == 0)					return Field::MaxBoundTextures;
	if (strcmp(str, "raytracingsupported") == 0)				return Field::RayTracingSupported;
	if (strcmp(str, "rayquerysupported") == 0)					return Field::RayQuerySupported;
	if (strcmp(str, "rasterorderviewsupport") == 0)				return Field::RasterOrderViewSupport;
	if (strcmp(str, "tessellationsupport") == 0)				return Field::TessellationSupport;
	if (strcmp(str, "vendorid") == 0)							return Field::VendorID;
	if (strcmp(str, "vram") == 0)								return Field::VRAM;
	if (strcmp(str, "waveopssupport") == 0)						return Field::WaveOpsSupport;
	if (strcmp(str, "multidrawindirect") == 0)					return Field::MultiDrawIndirect;
	if (strcmp(str, "indirectrootconstant") == 0)				return Field::IndirectRootConstant;
	if (strcmp(str, "builtindrawid") == 0)						return Field::BuiltinDrawID;
	if (strcmp(str, "indirectcommandbuffer") == 0)				return Field::IndirectCommandBuffer;
	if (strcmp(str, "geometryshadersupported") == 0)			return Field::GeometryShaderSupported;
	if (strcmp(str, "hdrsupported") == 0)						return Field::HDRSupported;
	if (strcmp(str, "timestampqueries") == 0)					return Field::TimestampQueries;
	if (strcmp(str, "occlusionqueries") == 0)					return Field::OcclusionQueries;
	if (strcmp(str, "pipelinestatsqueries") == 0)				return Field::PipelineStatsQueries;
	if (strcmp(str, "allowbuffertextureinsameheap") == 0)		return Field::AllowBufferTextureInSameHeap;
	if (strcmp(str, "raypipelinesupported") == 0)				return Field::RayPipelineSupported;
	if (strcmp(str, "softwarevrssupported") == 0)				return Field::SoftwareVRSSupported;
	if (strcmp(str, "tessellationindirectdrawsupported") == 0)	return Field::TessellationIndirectDrawSupported;
	if (strcmp(str, "cubemaptexturearraysupported") == 0)		return Field::CubeMapTextureArraySupported;
	if (strcmp(str, "amdasicfamily") == 0)		                return Field::AmdAsicFamily;

	return Field::Invalid;
}

const char* fieldToString(Field field)
{
	switch (field)
	{
		case Field::DeviceID: return "deviceid";
		case Field::DirectXFeatureLevel: return "directxfeaturelevel";
		case Field::GpuPresetLevel: return "gpupresetlevel";
		case Field::GraphicQueueSupported: return "graphicqueuesupported";
		case Field::IsHeadLess: return "isheadless";
		case Field::MaxBoundTextures: return "maxboundtextures";
		case Field::RayTracingSupported: return "raytracingsupported";
		case Field::RayQuerySupported: return "rayquerysupported";
		case Field::RasterOrderViewSupport: return "rasterorderviewsupport";
		case Field::TessellationSupport: return "tessellationsupport";
		case Field::VendorID: return "vendorid";
		case Field::VRAM: return "vram";
		case Field::WaveOpsSupport: return "waveopssupport";
		case Field::MultiDrawIndirect: return "multidrawindirect";
		case Field::IndirectRootConstant: return "indirectrootconstant";
		case Field::BuiltinDrawID: return "builtindrawid";
		case Field::IndirectCommandBuffer: return "indirectcommandbuffer";
		case Field::GeometryShaderSupported: return "geometryshadersupported";
		case Field::HDRSupported: return "hdrsupported";
		case Field::TimestampQueries: return "timestampqueries";
		case Field::OcclusionQueries: return "occlusionqueries";
		case Field::PipelineStatsQueries: return "pipelinestatsqueries";
		case Field::AllowBufferTextureInSameHeap: return "allowbuffertextureinsameheap";
		case Field::RayPipelineSupported: return "raypipelinesupported";
		case Field::SoftwareVRSSupported: return "softwarevrssupported";
		case Field::TessellationIndirectDrawSupported: return "tessellationindirectdrawsupported";
		case Field::CubeMapTextureArraySupported: return "cubemaptexturearraysupported";
		case Field::AmdAsicFamily: return "amdasicfamily";

		default: return "invalid";
	}
}

uint64_t getFieldValue(Field field, GPUSettings const* pSettings)
{
	switch (field)
	{
	case Field::DeviceID:
		return pSettings->mGpuVendorPreset.mModelId;

	case Field::GpuPresetLevel:
		return (uint64_t)pSettings->mGpuVendorPreset.mPresetLevel;

	case Field::MaxBoundTextures:
		return pSettings->mMaxBoundTextures;

	case Field::GraphicQueueSupported:
		return (uint64_t)pSettings->mGraphicsQueueSupported;

	case Field::RayTracingSupported:
		return (uint64_t)pSettings->mRaytracingSupported;

	case Field::RayQuerySupported:
		return (uint64_t)pSettings->mRayQuerySupported;

	case Field::RasterOrderViewSupport:
		return (uint64_t)pSettings->mROVsSupported;

	case Field::VendorID:
		return pSettings->mGpuVendorPreset.mVendorId;

	case Field::VRAM:
		return pSettings->mVRAM;

	case Field::TessellationSupport:
		return pSettings->mTessellationSupported;

	case Field::WaveOpsSupport:
		return (uint64_t)pSettings->mWaveOpsSupportFlags;

	case Field::MultiDrawIndirect:
		return (uint64_t)pSettings->mMultiDrawIndirect;

	case Field::IndirectRootConstant:
		return (uint64_t)pSettings->mIndirectRootConstant;

	case Field::BuiltinDrawID:
		return (uint64_t)pSettings->mBuiltinDrawID;

	case Field::IndirectCommandBuffer:
		return (uint64_t)pSettings->mIndirectCommandBuffer;

	case Field::GeometryShaderSupported:
		return (uint64_t)pSettings->mGeometryShaderSupported;

	case Field::HDRSupported:
		return (uint64_t)pSettings->mHDRSupported;

	case Field::TimestampQueries:
		return (uint64_t)pSettings->mTimestampQueries;

	case Field::OcclusionQueries:
		return (uint64_t)pSettings->mOcclusionQueries;

	case Field::PipelineStatsQueries:
		return (uint64_t)pSettings->mPipelineStatsQueries;

	case Field::AllowBufferTextureInSameHeap:
		return (uint64_t)pSettings->mAllowBufferTextureInSameHeap;

	case Field::RayPipelineSupported:
		return (uint64_t)pSettings->mRayPipelineSupported;

	case Field::SoftwareVRSSupported:
		return (uint64_t)pSettings->mSoftwareVRSSupported;
#if defined(METAL)
	case Field::TessellationIndirectDrawSupported:
		return (uint64_t)pSettings->mTessellationIndirectDrawSupported;

	case Field::CubeMapTextureArraySupported:
		return (uint64_t)pSettings->mCubeMapTextureArraySupported;
#if defined(TARGET_MACOS)
	case Field::IsHeadLess:
		return pSettings->mIsHeadLess;
#endif // TARGET_MACOS
#endif // METAL

#if defined(DIRECT3D11) || defined(DIRECT3D12)
	case Field::DirectXFeatureLevel:
		return pSettings->mFeatureLevel;
#endif

	case Field::AmdAsicFamily:
		return pSettings->mAmdAsicFamily;

	default:
		return INVALID_OPTION;
	}
}

bool compare(const char* cmp, uint64_t a, uint64_t b)
{
	if (strcmp(cmp, "<=") == 0) { return a <= b; }
	if (strcmp(cmp, "<") == 0) { return a < b; }
	if (strcmp(cmp, ">=") == 0) { return a >= b; }
	if (strcmp(cmp, ">") == 0) { return a > b; }
	if (strcmp(cmp, "==") == 0) { return a == b; }
	if (strcmp(cmp, "!=") == 0) { return a != b; }

	return false;
}

bool compare(const char* cmp, const char* a, const char* b)
{
	if (strcmp(cmp, "==") == 0) { return (strcmp(a, b) == 0); }
	if (strcmp(cmp, "!=") == 0) { return (strcmp(a, b) != 0); }

	return false;
}

uint32_t getSettingIndex(const char* settingName, uint32_t numSettings, const char** gameSettingNames)
{
	for (uint32_t i = 0; i < numSettings; ++i)
		if (strcmp(settingName, gameSettingNames[i]) == 0)
			return i;

	return INVALID_OPTION;
}

// --- Parsing Helpers --- //
char* stringToLower(char* str)
{
	for (char* p = str; *p != '\0'; ++p)
		*p = tolower(*p);
	return str;
}

bool contains(char* str, const char* substr)
{
	return strstr(str, substr) != nullptr;
}

void fsReadFromStreamLine(FileStream* stream, char* pOutLine)
{
	uint32_t charIndex = 0;
	while (!fsStreamAtEnd(stream))
	{
		char nextChar = 0;
		fsReadFromStream(stream, &nextChar, sizeof(nextChar));
		if (nextChar == 0 || nextChar == '\n')
		{
			break;
		}
		if (nextChar == '\r')
		{
			char newLine = 0;
			fsReadFromStream(stream, &newLine, sizeof(newLine));
			if (newLine == '\n')
			{
				break;
			}
			else
			{
				// We're not looking at a "\r\n" sequence, so add the '\r' to the buffer.
				fsSeekStream(stream, SBO_CURRENT_POSITION, -1);
			}
		}
		pOutLine[charIndex++] = nextChar;
	}

	pOutLine[charIndex] = 0;
}


void tokenizeLine(const char* pLine, const char* pLineEnd, uint32_t numTokens, char** pTokens)
{
	//  initialize all tokens to empty string
	for (uint32_t i = 0; i < numTokens; ++i)
		pTokens[i][0] = '\0';

	for (uint32_t i = 0; pLine < pLineEnd && i < numTokens; ++i)
	{
		const char* begin = pLine;
		const char* end = pLine + strcspn(pLine, ";");

		if (end > pLineEnd) end = pLineEnd;

		pLine = end + 1;

		//  Remove whitespace from the front and end
		while (begin != end && isspace(*begin))
			++begin;
		while (begin != end && isspace(end[-1]))
			--end;

		ptrdiff_t length = end - begin;
		//  NOTE: the last character must be NULL, this assert makes sure the string isnt a
		//  full 256 characters, as that would leave no room for a null-terminator
		ASSERT(length < MAX_GPU_VENDOR_STRING_LENGTH - 1);

		strncpy(pTokens[i], begin, length);
		//  set token to be NUL-terminated
		pTokens[i][length] = '\0';
	}
}

GPUPresetLevel getSinglePresetLevel(const char* line, const char* inVendorId, const char* inModelId, const char* inRevId)
{
	char vendorId[MAX_GPU_VENDOR_STRING_LENGTH] = {};
	char deviceId[MAX_GPU_VENDOR_STRING_LENGTH] = {};
	GPUPresetLevel presetLevel = {};
	char gpuName[MAX_GPU_VENDOR_STRING_LENGTH] = {};
	char revisionId[MAX_GPU_VENDOR_STRING_LENGTH] = {};

	//check if current vendor line is one of the selected gpu's
	if (!parseConfigLine(line, inVendorId, inModelId, NULL, vendorId, deviceId, revisionId, gpuName, &presetLevel))
		return GPU_PRESET_NONE;

	//if we have a revision Id then we want to match it as well
	if (stricmp(inRevId, "0x00") != 0 && strlen(revisionId) && stricmp(revisionId, "0x00") != 0 && stricmp(inRevId, revisionId) != 0)
		return GPU_PRESET_NONE;

	return presetLevel;
}

bool parseConfigLine(
	const char* pLine,
	const char* pInVendorId,
	const char* pInModelId,
	const char* pInModelName,
	char pOutVendorId[MAX_GPU_VENDOR_STRING_LENGTH],
	char pOutModelId[MAX_GPU_VENDOR_STRING_LENGTH],
	char pOutRevisionId[MAX_GPU_VENDOR_STRING_LENGTH],
	char pOutModelName[MAX_GPU_VENDOR_STRING_LENGTH],
	GPUPresetLevel* pOutPresetLevel)
{
	const char* pOrigLine = pLine;
	ASSERT(pLine && pOutPresetLevel);
	*pOutPresetLevel = GPU_PRESET_LOW;

	// exclude comments from line
	size_t lineSize = strcspn(pLine, "#");
	const char* pLineEnd = pLine + lineSize;

	// Exclude whitespace in the beginning (for early exit)
	while (pLine != pLineEnd && isspace(*pLine))
		++pLine;

	if (pLine == pLineEnd)
		return false;

	char presetLevel[MAX_GPU_VENDOR_STRING_LENGTH];

	char* tokens[] = {
		pOutVendorId,
		pOutModelId,
		presetLevel,
		pOutModelName,
		pOutRevisionId,
		// codename is not used
	};

	uint32_t numTokens = sizeof(tokens) / sizeof(tokens[0]);
	tokenizeLine(pLine, pLineEnd, numTokens, tokens);

	// validate required fields
	if ((pOutVendorId[0] == '\0' ||
		pOutModelId[0] == '\0' ||
		presetLevel[0] == '\0' ||
		pOutModelName[0] == '\0') &&
		(strcmp(pOutVendorId,"BEGIN_GPU_SELECTION") > 0) &&
		(strcmp(pOutVendorId, "CHOICE") > 0) &&
		(strcmp(pOutVendorId, "END_GPU_SELECTION") > 0)
		)
	{
		LOGF(eWARNING, "GPU config requires VendorId, DeviceId, Classification and Name. "
			"Following line has invalid format:\n'%s'", pOrigLine);
		return false;
	}

	// convert ids to lower case
	stringToLower(pOutVendorId);
	stringToLower(pOutModelId);
	stringToLower(presetLevel);

	// Parsing logic

	*pOutPresetLevel = stringToPresetLevel(presetLevel);

	bool success = true;

	if (pInVendorId)
		success = success && strcmp(pInVendorId, pOutVendorId) == 0;

	if (pInModelId)
		success = success && strcmp(pInModelId, pOutModelId) == 0;

	if (pInModelName)
		success = success && strcmp(pInModelName, pOutModelName) == 0;

	return success;
}

void parseExtendedConfigLine(
  const char*					pLine,
	ExtendedSettings*   pExtendedSettings,
  GPUSettings const*	pGpuSettings)
{
  const char* origLine = pLine;
	ASSERT(pExtendedSettings && pExtendedSettings->pSettings);

	// exclude comments from the line
  size_t lineSize = strcspn(pLine, "#");
  const char* pLineEnd = pLine + lineSize;

	while (pLine != pLineEnd && isspace(*pLine))
		++pLine;
  if (pLine == pLineEnd) return;

  char action[MAX_GPU_VENDOR_STRING_LENGTH];
  char presetName[MAX_GPU_VENDOR_STRING_LENGTH];
  char presetValues[MAX_GPU_VENDOR_STRING_LENGTH];
  char presetOverride[MAX_GPU_VENDOR_STRING_LENGTH];

  char* tokens[] =
  {
    action,
    presetName,
    presetValues,
    presetOverride // null on PRESET lines
  };
  uint32_t numTokens = sizeof(tokens) / sizeof(tokens[0]);
  tokenizeLine(pLine, pLineEnd, numTokens, tokens);

  uint32_t index = getSettingIndex(presetName, pExtendedSettings->mNumSettings, pExtendedSettings->ppSettingNames);
  if (index == INVALID_OPTION || index >= pExtendedSettings->mNumSettings)
  {
    LOGF(eDEBUG, "Extended Config| Setting name ignored: '%s' from line: '%s'", presetName, origLine);
    return;
  }

  uint32_t* pRenderSetting = &pExtendedSettings->pSettings[index];

  if (strcmp(action, "OPT") == 0)
  {
    parseOption(pRenderSetting, presetValues, pGpuSettings);
  }
  else if (strcmp(action, "RULE") == 0)
  {
    parseRule(pRenderSetting, presetValues, atoi(presetOverride), pGpuSettings);
  }
  else
  {
    LOGF(eDEBUG, "Extended Config| Unknown action requested: '%s'", action);
  }
}

void parseOption(
	uint32_t*						pRenderSetting,
	char*								gameSettingValues,
	GPUSettings const*	pGpuSettings)
{
  GPUPresetLevel currentPresetLevel = pGpuSettings->mGpuVendorPreset.mPresetLevel;

  char* pLine = gameSettingValues;
  char* pLineEnd = pLine + strlen(pLine);

  while (pLine < pLineEnd)  // Each iteration reads in a preset level and a value
  {
    char* begin = pLine;

    size_t length = strcspn(begin, " ,");
    ASSERT(length < MAX_GPU_VENDOR_STRING_LENGTH - 1);

    char presetLevel[MAX_GPU_VENDOR_STRING_LENGTH];
    strncpy(presetLevel, begin, length);
    presetLevel[length] = '\0';
    GPUPresetLevel parsedPresetLevel = stringToPresetLevel(stringToLower(presetLevel));

    //  skip past the preset level, read in the preset value
    begin += length + strspn(begin + length, " ,");
    //  NOTE: if the preset value is omitted this is undefined behavior.
    //  There is no way to detect errnous state; strtol is suggested for detecting such errors.
    uint32_t value = atoi(begin);

    //  skip past the preset value and delimiter
    pLine = begin + strspn(begin, " ,0123456789");

    if (parsedPresetLevel >= GPU_PRESET_LOW && currentPresetLevel >= parsedPresetLevel)
    {
      *pRenderSetting = value;
    }
  }
}

void parseRule(
  uint32_t *          pGameSetting,
  char *              pGameSettingConstraints,
  uint32_t            gameSettingOverride,
	GPUSettings const*	pGpuSettings)
{
  char* pLine = pGameSettingConstraints;
  char* pLineEnd = pLine + strlen(pLine);

  while (pLine < pLineEnd)
  {
    char* begin = pLine;

    //  read in the field name
    size_t length = strcspn(begin, " <=>!");
    ASSERT(length < MAX_GPU_VENDOR_STRING_LENGTH - 1);

    char fieldName[MAX_GPU_VENDOR_STRING_LENGTH];
    strncpy(fieldName, begin, length);
    fieldName[length] = '\0';

    begin += length + strspn(begin + length, " ,");
    //  read in the comparator
    length = strspn(begin, "<=>!");
    char comparator[3] = { 0 }; // support <, <=, >, >=, ==, !=, and a NUL terminator
    strncpy(comparator, begin, length);

    begin += strspn(begin, " <=>!");
    //  read in the value relative to the field
    char parsedValue[MAX_GPU_VENDOR_STRING_LENGTH];
    length = strcspn(begin, ",");
    strncpy(parsedValue, begin, length);
    parsedValue[length] = '\0';

    begin += length;
    pLine = begin + strspn(begin, " ,");

		Field field = stringToField(stringToLower(fieldName));
		uint64_t fieldValue = getFieldValue(field, pGpuSettings);
		if (fieldValue == INVALID_OPTION)
		{
			LOGF(eDEBUG, "Extended Config| Field not used: '%s'.", fieldName);
			return;
		}

		//  Interpret hexadecimal fields as hex, and all others as decimal
		int base = (field == VendorID || field == DeviceID) ? 16 : 10;
		//  if the value read in fails the comparison check, this rule does not apply
		if (!compare(comparator, fieldValue, (uint64_t)strtoll(parsedValue, NULL, base)))
			return;
  }

  //  if all constraints pass, override the preset value
  *pGameSetting = gameSettingOverride;
}
///////////////////////////////////////////////////////////
