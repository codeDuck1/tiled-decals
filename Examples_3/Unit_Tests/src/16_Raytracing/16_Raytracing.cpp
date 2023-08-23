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

// Unit Test to create Bottom and Top Level Acceleration Structures using Raytracing API.



//Interfaces
#include "../../../../Common_3/Application/Interfaces/ICameraController.h"
#include "../../../../Common_3/Application/Interfaces/IApp.h"
#include "../../../../Common_3/Utilities/Interfaces/ILog.h"
#include "../../../../Common_3/Utilities/Interfaces/IFileSystem.h"
#include "../../../../Common_3/Utilities/Interfaces/ITime.h"
#include "../../../../Common_3/Application/Interfaces/IProfiler.h"
#include "../../../../Common_3/Game/Interfaces/IScripting.h"
#include "../../../../Common_3/Application/Interfaces/IInput.h"
#include "../../../../Common_3/Application/Interfaces/IUI.h"
#include "../../../../Common_3/Application/Interfaces/IFont.h"
#include "../../../../Common_3/Application/Interfaces/IScreenshot.h"

#include "../../../../Common_3/Graphics/Interfaces/IGraphics.h"
#include "../../../../Common_3/Resources/ResourceLoader/Interfaces/IResourceLoader.h"

#include "../../../../Common_3/Utilities/RingBuffer.h"

// Raytracing
#include "../../../../Common_3/Graphics/Interfaces/IRay.h"

//Math
#include "../../../../Common_3/Utilities/Math/MathTypes.h"

#define NO_FSL_DEFINITIONS
#include "Shaders/FSL/Shared.fsl.h"

#include "../../../../Common_3/Utilities/Interfaces/IMemory.h"


// USE_DENOISER to 1 in the #if block below.
#if defined(METAL)
#define USE_DENOISER 0
// Cannot have read_write access on texture on some GPUs
#define UAV_RW_FALLBACK 1
#else
#define USE_DENOISER 0
#define UAV_RW_FALLBACK 0
#endif

#define USE_RAY_QUERY 1

ICameraController* pCameraController = NULL;

ProfileToken gGpuProfileToken;

enum RaytracingTechnique
{
	RAY_QUERY = 0,
	RAY_PIPELINE,
	RAYTRACING_TECHNIQUE_COUNT
};
bool gRaytracingSupported = false;
bool gRayPipelineSupported = false;
bool gRayQuerySupported = false;
uint32_t gRaytracingTechnique = RAY_QUERY;

//Sponza
const char* gModel_Sponza_File = "Sponza.bin";

const char* pMaterialImageFileNames[] = {
    "SponzaPBR_Textures/ao.tex",
    "SponzaPBR_Textures/ao.tex",
    "SponzaPBR_Textures/ao.tex",
    "SponzaPBR_Textures/ao.tex",
    "SponzaPBR_Textures/ao.tex",

    //common
    "SponzaPBR_Textures/ao.tex",
    "SponzaPBR_Textures/Dielectric_metallic.tex",
    "SponzaPBR_Textures/Metallic_metallic.tex",
    "SponzaPBR_Textures/gi_flag.tex",

    //Background
    "SponzaPBR_Textures/Background/Background_Albedo.tex",
    "SponzaPBR_Textures/Background/Background_Normal.tex",
    "SponzaPBR_Textures/Background/Background_Roughness.tex",

    //ChainTexture
    "SponzaPBR_Textures/ChainTexture/ChainTexture_Albedo.tex",
    "SponzaPBR_Textures/ChainTexture/ChainTexture_Metallic.tex",
    "SponzaPBR_Textures/ChainTexture/ChainTexture_Normal.tex",
    "SponzaPBR_Textures/ChainTexture/ChainTexture_Roughness.tex",

    //Lion
    "SponzaPBR_Textures/Lion/Lion_Albedo.tex",
    "SponzaPBR_Textures/Lion/Lion_Normal.tex",
    "SponzaPBR_Textures/Lion/Lion_Roughness.tex",

    //Sponza_Arch
    "SponzaPBR_Textures/Sponza_Arch/Sponza_Arch_diffuse.tex",
    "SponzaPBR_Textures/Sponza_Arch/Sponza_Arch_normal.tex",
    "SponzaPBR_Textures/Sponza_Arch/Sponza_Arch_roughness.tex",

    //Sponza_Bricks
    "SponzaPBR_Textures/Sponza_Bricks/Sponza_Bricks_a_Albedo.tex",
    "SponzaPBR_Textures/Sponza_Bricks/Sponza_Bricks_a_Normal.tex",
    "SponzaPBR_Textures/Sponza_Bricks/Sponza_Bricks_a_Roughness.tex",

    //Sponza_Ceiling
    "SponzaPBR_Textures/Sponza_Ceiling/Sponza_Ceiling_diffuse.tex",
    "SponzaPBR_Textures/Sponza_Ceiling/Sponza_Ceiling_normal.tex",
    "SponzaPBR_Textures/Sponza_Ceiling/Sponza_Ceiling_roughness.tex",

    //Sponza_Column
    "SponzaPBR_Textures/Sponza_Column/Sponza_Column_a_diffuse.tex",
    "SponzaPBR_Textures/Sponza_Column/Sponza_Column_a_normal.tex",
    "SponzaPBR_Textures/Sponza_Column/Sponza_Column_a_roughness.tex",

    "SponzaPBR_Textures/Sponza_Column/Sponza_Column_b_diffuse.tex",
    "SponzaPBR_Textures/Sponza_Column/Sponza_Column_b_normal.tex",
    "SponzaPBR_Textures/Sponza_Column/Sponza_Column_b_roughness.tex",

    "SponzaPBR_Textures/Sponza_Column/Sponza_Column_c_diffuse.tex",
    "SponzaPBR_Textures/Sponza_Column/Sponza_Column_c_normal.tex",
    "SponzaPBR_Textures/Sponza_Column/Sponza_Column_c_roughness.tex",

    //Sponza_Curtain
    "SponzaPBR_Textures/Sponza_Curtain/Sponza_Curtain_Blue_diffuse.tex",
    "SponzaPBR_Textures/Sponza_Curtain/Sponza_Curtain_Blue_normal.tex",

    "SponzaPBR_Textures/Sponza_Curtain/Sponza_Curtain_Green_diffuse.tex",
    "SponzaPBR_Textures/Sponza_Curtain/Sponza_Curtain_Green_normal.tex",

    "SponzaPBR_Textures/Sponza_Curtain/Sponza_Curtain_Red_diffuse.tex",
    "SponzaPBR_Textures/Sponza_Curtain/Sponza_Curtain_Red_normal.tex",

    "SponzaPBR_Textures/Sponza_Curtain/Sponza_Curtain_metallic.tex",
    "SponzaPBR_Textures/Sponza_Curtain/Sponza_Curtain_roughness.tex",

    //Sponza_Details
    "SponzaPBR_Textures/Sponza_Details/Sponza_Details_diffuse.tex",
    "SponzaPBR_Textures/Sponza_Details/Sponza_Details_metallic.tex",
    "SponzaPBR_Textures/Sponza_Details/Sponza_Details_normal.tex",
    "SponzaPBR_Textures/Sponza_Details/Sponza_Details_roughness.tex",

    //Sponza_Fabric
    "SponzaPBR_Textures/Sponza_Fabric/Sponza_Fabric_Blue_diffuse.tex",
    "SponzaPBR_Textures/Sponza_Fabric/Sponza_Fabric_Blue_normal.tex",

    "SponzaPBR_Textures/Sponza_Fabric/Sponza_Fabric_Green_diffuse.tex",
    "SponzaPBR_Textures/Sponza_Fabric/Sponza_Fabric_Green_normal.tex",

    "SponzaPBR_Textures/Sponza_Fabric/Sponza_Fabric_metallic.tex",
    "SponzaPBR_Textures/Sponza_Fabric/Sponza_Fabric_roughness.tex",

    "SponzaPBR_Textures/Sponza_Fabric/Sponza_Fabric_Red_diffuse.tex",
    "SponzaPBR_Textures/Sponza_Fabric/Sponza_Fabric_Red_normal.tex",

    //Sponza_FlagPole
    "SponzaPBR_Textures/Sponza_FlagPole/Sponza_FlagPole_diffuse.tex",
    "SponzaPBR_Textures/Sponza_FlagPole/Sponza_FlagPole_normal.tex",
    "SponzaPBR_Textures/Sponza_FlagPole/Sponza_FlagPole_roughness.tex",

    //Sponza_Floor
    "SponzaPBR_Textures/Sponza_Floor/Sponza_Floor_diffuse.tex",
    "SponzaPBR_Textures/Sponza_Floor/Sponza_Floor_normal.tex",
    "SponzaPBR_Textures/Sponza_Floor/Sponza_Floor_roughness.tex",

    //Sponza_Roof
    "SponzaPBR_Textures/Sponza_Roof/Sponza_Roof_diffuse.tex",
    "SponzaPBR_Textures/Sponza_Roof/Sponza_Roof_normal.tex",
    "SponzaPBR_Textures/Sponza_Roof/Sponza_Roof_roughness.tex",

    //Sponza_Thorn
    "SponzaPBR_Textures/Sponza_Thorn/Sponza_Thorn_diffuse.tex",
    "SponzaPBR_Textures/Sponza_Thorn/Sponza_Thorn_normal.tex",
    "SponzaPBR_Textures/Sponza_Thorn/Sponza_Thorn_roughness.tex",

    //Vase
    "SponzaPBR_Textures/Vase/Vase_diffuse.tex",
    "SponzaPBR_Textures/Vase/Vase_normal.tex",
    "SponzaPBR_Textures/Vase/Vase_roughness.tex",

    //VaseHanging
    "SponzaPBR_Textures/VaseHanging/VaseHanging_diffuse.tex",
    "SponzaPBR_Textures/VaseHanging/VaseHanging_normal.tex",
    "SponzaPBR_Textures/VaseHanging/VaseHanging_roughness.tex",

    //VasePlant
    "SponzaPBR_Textures/VasePlant/VasePlant_diffuse.tex",
    "SponzaPBR_Textures/VasePlant/VasePlant_normal.tex",
    "SponzaPBR_Textures/VasePlant/VasePlant_roughness.tex",

    //VaseRound
    "SponzaPBR_Textures/VaseRound/VaseRound_diffuse.tex",
    "SponzaPBR_Textures/VaseRound/VaseRound_normal.tex",
    "SponzaPBR_Textures/VaseRound/VaseRound_roughness.tex",

    "lion/lion_albedo.tex",
    "lion/lion_specular.tex",
    "lion/lion_normal.tex",
};

struct PropData
{
	Geometry* pGeom;
    Buffer* pMaterialIdStream; // one per primitive
	Buffer* pMaterialTexturesStream; // 5 per material.
};

PropData SponzaProp;

#define TOTAL_IMGS 84
Texture* pMaterialTextures[TOTAL_IMGS];

int gSponzaTextureIndexForMaterial[26][5] = {};

uint32_t gFontID = 0;

struct PathTracingData {
	mat4 mHistoryProjView;
	float3 mHistoryLightDirection;
	uint mFrameIndex;
	uint mHaltonIndex;
	uint mLastCameraMoveFrame;
};

void AssignSponzaTextures()
{
	int AO = 5;
	int NoMetallic = 6;

	//00 : leaf
	gSponzaTextureIndexForMaterial[0][0] = 66;
	gSponzaTextureIndexForMaterial[0][1] = 67;
	gSponzaTextureIndexForMaterial[0][2] = NoMetallic;
	gSponzaTextureIndexForMaterial[0][3] = 68;
	gSponzaTextureIndexForMaterial[0][4] = AO;

	//01 : vase_round
	gSponzaTextureIndexForMaterial[1][0] = 78;
	gSponzaTextureIndexForMaterial[1][1] = 79;
	gSponzaTextureIndexForMaterial[1][2] = NoMetallic;
	gSponzaTextureIndexForMaterial[1][3] = 80;
	gSponzaTextureIndexForMaterial[1][4] = AO;

	// 02 : 16___Default (gi_flag)
	gSponzaTextureIndexForMaterial[2][0] = 8;
	gSponzaTextureIndexForMaterial[2][1] = 8;    // !!!!!!
	gSponzaTextureIndexForMaterial[2][2] = NoMetallic;
	gSponzaTextureIndexForMaterial[2][3] = 8;    // !!!!!
	gSponzaTextureIndexForMaterial[2][4] = AO;

	//03 : Material__57 (Plant)
	gSponzaTextureIndexForMaterial[3][0] = 75;
	gSponzaTextureIndexForMaterial[3][1] = 76;
	gSponzaTextureIndexForMaterial[3][2] = NoMetallic;
	gSponzaTextureIndexForMaterial[3][3] = 77;
	gSponzaTextureIndexForMaterial[3][4] = AO;

	// 04 : Material__298
	gSponzaTextureIndexForMaterial[4][0] = 9;
	gSponzaTextureIndexForMaterial[4][1] = 10;
	gSponzaTextureIndexForMaterial[4][2] = NoMetallic;
	gSponzaTextureIndexForMaterial[4][3] = 11;
	gSponzaTextureIndexForMaterial[4][4] = AO;

	// 05 : bricks
	gSponzaTextureIndexForMaterial[5][0] = 22;
	gSponzaTextureIndexForMaterial[5][1] = 23;
	gSponzaTextureIndexForMaterial[5][2] = NoMetallic;
	gSponzaTextureIndexForMaterial[5][3] = 24;
	gSponzaTextureIndexForMaterial[5][4] = AO;

	// 06 :  arch
	gSponzaTextureIndexForMaterial[6][0] = 19;
	gSponzaTextureIndexForMaterial[6][1] = 20;
	gSponzaTextureIndexForMaterial[6][2] = NoMetallic;
	gSponzaTextureIndexForMaterial[6][3] = 21;
	gSponzaTextureIndexForMaterial[6][4] = AO;

	// 07 : ceiling
	gSponzaTextureIndexForMaterial[7][0] = 25;
	gSponzaTextureIndexForMaterial[7][1] = 26;
	gSponzaTextureIndexForMaterial[7][2] = NoMetallic;
	gSponzaTextureIndexForMaterial[7][3] = 27;
	gSponzaTextureIndexForMaterial[7][4] = AO;

	// 08 : column_a
	gSponzaTextureIndexForMaterial[8][0] = 28;
	gSponzaTextureIndexForMaterial[8][1] = 29;
	gSponzaTextureIndexForMaterial[8][2] = NoMetallic;
	gSponzaTextureIndexForMaterial[8][3] = 30;
	gSponzaTextureIndexForMaterial[8][4] = AO;

	// 09 : Floor
	gSponzaTextureIndexForMaterial[9][0] = 60;
	gSponzaTextureIndexForMaterial[9][1] = 61;
	gSponzaTextureIndexForMaterial[9][2] = NoMetallic;
	gSponzaTextureIndexForMaterial[9][3] = 6;
	gSponzaTextureIndexForMaterial[9][4] = AO;

	// 10 : column_c
	gSponzaTextureIndexForMaterial[10][0] = 34;
	gSponzaTextureIndexForMaterial[10][1] = 35;
	gSponzaTextureIndexForMaterial[10][2] = NoMetallic;
	gSponzaTextureIndexForMaterial[10][3] = 36;
	gSponzaTextureIndexForMaterial[10][4] = AO;

	// 11 : details
	gSponzaTextureIndexForMaterial[11][0] = 45;
	gSponzaTextureIndexForMaterial[11][1] = 47;
	gSponzaTextureIndexForMaterial[11][2] = 46;
	gSponzaTextureIndexForMaterial[11][3] = 48;
	gSponzaTextureIndexForMaterial[11][4] = AO;

	// 12 : column_b
	gSponzaTextureIndexForMaterial[12][0] = 31;
	gSponzaTextureIndexForMaterial[12][1] = 32;
	gSponzaTextureIndexForMaterial[12][2] = NoMetallic;
	gSponzaTextureIndexForMaterial[12][3] = 33;
	gSponzaTextureIndexForMaterial[12][4] = AO;

	// 13 : flagpole
	gSponzaTextureIndexForMaterial[13][0] = 57;
	gSponzaTextureIndexForMaterial[13][1] = 58;
	gSponzaTextureIndexForMaterial[13][2] = NoMetallic;
	gSponzaTextureIndexForMaterial[13][3] = 59;
	gSponzaTextureIndexForMaterial[13][4] = AO;

	// 14 : fabric_e (green)
	gSponzaTextureIndexForMaterial[14][0] = 51;
	gSponzaTextureIndexForMaterial[14][1] = 52;
	gSponzaTextureIndexForMaterial[14][2] = 53;
	gSponzaTextureIndexForMaterial[14][3] = 54;
	gSponzaTextureIndexForMaterial[14][4] = AO;

	// 15 : fabric_d (blue)
	gSponzaTextureIndexForMaterial[15][0] = 49;
	gSponzaTextureIndexForMaterial[15][1] = 50;
	gSponzaTextureIndexForMaterial[15][2] = 53;
	gSponzaTextureIndexForMaterial[15][3] = 54;
	gSponzaTextureIndexForMaterial[15][4] = AO;

	// 16 : fabric_a (red)
	gSponzaTextureIndexForMaterial[16][0] = 55;
	gSponzaTextureIndexForMaterial[16][1] = 56;
	gSponzaTextureIndexForMaterial[16][2] = 53;
	gSponzaTextureIndexForMaterial[16][3] = 54;
	gSponzaTextureIndexForMaterial[16][4] = AO;

	// 17 : fabric_g (curtain_blue)
	gSponzaTextureIndexForMaterial[17][0] = 37;
	gSponzaTextureIndexForMaterial[17][1] = 38;
	gSponzaTextureIndexForMaterial[17][2] = 43;
	gSponzaTextureIndexForMaterial[17][3] = 44;
	gSponzaTextureIndexForMaterial[17][4] = AO;

	// 18 : fabric_c (curtain_red)
	gSponzaTextureIndexForMaterial[18][0] = 41;
	gSponzaTextureIndexForMaterial[18][1] = 42;
	gSponzaTextureIndexForMaterial[18][2] = 43;
	gSponzaTextureIndexForMaterial[18][3] = 44;
	gSponzaTextureIndexForMaterial[18][4] = AO;

	// 19 : fabric_f (curtain_green)
	gSponzaTextureIndexForMaterial[19][0] = 39;
	gSponzaTextureIndexForMaterial[19][1] = 40;
	gSponzaTextureIndexForMaterial[19][2] = 43;
	gSponzaTextureIndexForMaterial[19][3] = 44;
	gSponzaTextureIndexForMaterial[19][4] = AO;

	// 20 : chain
	gSponzaTextureIndexForMaterial[20][0] = 12;
	gSponzaTextureIndexForMaterial[20][1] = 14;
	gSponzaTextureIndexForMaterial[20][2] = 13;
	gSponzaTextureIndexForMaterial[20][3] = 15;
	gSponzaTextureIndexForMaterial[20][4] = AO;

	// 21 : vase_hanging
	gSponzaTextureIndexForMaterial[21][0] = 72;
	gSponzaTextureIndexForMaterial[21][1] = 73;
	gSponzaTextureIndexForMaterial[21][2] = NoMetallic;
	gSponzaTextureIndexForMaterial[21][3] = 74;
	gSponzaTextureIndexForMaterial[21][4] = AO;

	// 22 : vase
	gSponzaTextureIndexForMaterial[22][0] = 69;
	gSponzaTextureIndexForMaterial[22][1] = 70;
	gSponzaTextureIndexForMaterial[22][2] = NoMetallic;
	gSponzaTextureIndexForMaterial[22][3] = 71;
	gSponzaTextureIndexForMaterial[22][4] = AO;

	// 23 : Material__25 (lion)
	gSponzaTextureIndexForMaterial[23][0] = 16;
	gSponzaTextureIndexForMaterial[23][1] = 17;
	gSponzaTextureIndexForMaterial[23][2] = NoMetallic;
	gSponzaTextureIndexForMaterial[23][3] = 18;
	gSponzaTextureIndexForMaterial[23][4] = AO;

	// 24 : roof
	gSponzaTextureIndexForMaterial[24][0] = 63;
	gSponzaTextureIndexForMaterial[24][1] = 64;
	gSponzaTextureIndexForMaterial[24][2] = NoMetallic;
	gSponzaTextureIndexForMaterial[24][3] = 65;
	gSponzaTextureIndexForMaterial[24][4] = AO;

	// 25 : Material__47 - it seems missing
	gSponzaTextureIndexForMaterial[25][0] = 19;
	gSponzaTextureIndexForMaterial[25][1] = 20;
	gSponzaTextureIndexForMaterial[25][2] = NoMetallic;
	gSponzaTextureIndexForMaterial[25][3] = 21;
	gSponzaTextureIndexForMaterial[25][4] = AO;
}

bool initSponza()
{
	for (int i = 0; i < TOTAL_IMGS; ++i)
	{
		TextureLoadDesc textureDesc = {};
		textureDesc.pFileName = pMaterialImageFileNames[i];
		textureDesc.ppTexture = &pMaterialTextures[i];
		if (strstr(pMaterialImageFileNames[i], "Albedo") ||
			strstr(pMaterialImageFileNames[i], "albedo") ||
			strstr(pMaterialImageFileNames[i], "diffuse"))
			textureDesc.mCreationFlag = TEXTURE_CREATION_FLAG_SRGB;
		addResource(&textureDesc, NULL);
	}

	VertexLayout vertexLayout = {};
	vertexLayout.mBindingCount = 3;
	vertexLayout.mAttribCount = 3;

	vertexLayout.mAttribs[0].mSemantic = SEMANTIC_POSITION;
	vertexLayout.mAttribs[0].mFormat = TinyImageFormat_R32G32B32_SFLOAT;
	vertexLayout.mAttribs[0].mBinding = 0;
	vertexLayout.mAttribs[0].mLocation = 0;
	vertexLayout.mAttribs[0].mOffset = 0;
	vertexLayout.mAttribs[1].mSemantic = SEMANTIC_NORMAL;
	vertexLayout.mAttribs[1].mFormat = TinyImageFormat_R32_UINT;
	vertexLayout.mAttribs[1].mLocation = 1;
	vertexLayout.mAttribs[1].mBinding = 1;
	vertexLayout.mAttribs[1].mOffset = 0;
	vertexLayout.mAttribs[2].mSemantic = SEMANTIC_TEXCOORD0;
	vertexLayout.mAttribs[2].mFormat = TinyImageFormat_R32_UINT;
	vertexLayout.mAttribs[2].mLocation = 2;
	vertexLayout.mAttribs[2].mBinding = 2;
	vertexLayout.mAttribs[2].mOffset = 0;

	SyncToken token = {};
	GeometryLoadDesc loadDesc = {};
	loadDesc.pFileName = gModel_Sponza_File;
	loadDesc.ppGeometry = &SponzaProp.pGeom;
	loadDesc.pVertexLayout = &vertexLayout;
	loadDesc.mFlags = GEOMETRY_LOAD_FLAG_RAYTRACING_INPUT;
	addResource(&loadDesc, &token);

	waitForToken(&token);

	uint32_t gMaterialIds[] =
	{
		0, 3, 1, 4, 5, 6, 7, 8, 6, 9, 7, 6, 10, 5, 7, 5, 6,
		7, 6, 7, 6, 7, 6, 7, 6, 7, 6, 7, 6, 7, 6, 7, 6, 7,
		6, 5, 6, 5, 11, 5, 11, 5, 11, 5, 10, 5, 9, 8, 6, 12,
		2, 5, 13, 0, 14, 15, 16, 14, 15, 14, 16, 15, 13, 17, 18,
		19, 18, 19, 18, 17, 19, 18, 17, 20, 21, 20, 21, 20, 21, 20,
		21, 3, 1, 3, 1, 3, 1, 3, 1, 3, 1, 3, 1, 3, 1, 22, 23, 4, 23, 4, 5, 24, 5,
	};

	uint32_t totalPrimitiveCount = SponzaProp.pGeom->mIndexCount / 3;
	BufferLoadDesc desc = {};
	desc.mDesc.mDescriptors = DESCRIPTOR_TYPE_BUFFER_RAW;
	desc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
	desc.mDesc.mStartState = RESOURCE_STATE_SHADER_RESOURCE;
	desc.mDesc.mSize = totalPrimitiveCount * sizeof(uint32_t);
	desc.mDesc.mElementCount = totalPrimitiveCount;
	desc.ppBuffer = &SponzaProp.pMaterialIdStream;
	addResource(&desc, NULL);

	BufferUpdateDesc updateDesc = {};
	updateDesc.pBuffer = SponzaProp.pMaterialIdStream;
	updateDesc.mCurrentState = desc.mDesc.mStartState;
	beginUpdateResource(&updateDesc);

	for (uint32_t i = 0, count = 0; i < SponzaProp.pGeom->mDrawArgCount; ++i)
    {
		size_t meshPrimitiveCount = SponzaProp.pGeom->pDrawArgs[i].mIndexCount / 3;
		for (uint32_t j = 0; j < meshPrimitiveCount; ++j)
		{
			((uint32_t*)updateDesc.pMappedData)[count++] = gMaterialIds[i];
		}
	}

	endUpdateResource(&updateDesc);

	AssignSponzaTextures();

	desc.mDesc.mSize = sizeof(gSponzaTextureIndexForMaterial);
	desc.mDesc.mElementCount = (uint32_t)(desc.mDesc.mSize / 4);
	desc.ppBuffer = &SponzaProp.pMaterialTexturesStream;
	desc.pData = gSponzaTextureIndexForMaterial;
	addResource(&desc, NULL);

	return true;
}

void exitSponza()
{
	if (!SponzaProp.pGeom)
		return;

    for (int i = 0; i < TOTAL_IMGS; ++i)
		removeResource(pMaterialTextures[i]);

	removeResource(SponzaProp.pGeom);
	removeResource(SponzaProp.pMaterialIdStream);
	removeResource(SponzaProp.pMaterialTexturesStream);

	SponzaProp = {};
}

static float haltonSequence(uint index, uint base)
{
    float f = 1.f;
    float r = 0.f;

    while (index > 0) {
        f /= (float)base;
        r += f * (float)(index % base);
        index /= base;

    }

    return r;
}

class UnitTest_NativeRaytracing : public IApp
{
public:
	UnitTest_NativeRaytracing()
	{
#ifdef TARGET_IOS
		mSettings.mContentScaleFactor = 1.f;
#endif
        ReadCmdArgs();
	}

    void ReadCmdArgs()
    {
        for (int i = 0; i < argc; i += 1)
        {
            if (strcmp(argv[i], "-w") == 0 && i + 1 < argc)
                mSettings.mWidth = min(max(atoi(argv[i + 1]), 64), 10000);
            else if (strcmp(argv[i], "-h") == 0 && i + 1 < argc)
                mSettings.mHeight = min(max(atoi(argv[i + 1]), 64), 10000);
            else if (strcmp(argv[i], "-f") == 0)
            {
                mSettings.mFullScreen = true;
            }
        }
    }

	bool Init()
	{
		// FILE PATHS
		fsSetPathForResourceDir(pSystemFileIO, RM_CONTENT, RD_SHADER_BINARIES, "CompiledShaders");
		fsSetPathForResourceDir(pSystemFileIO, RM_CONTENT, RD_GPU_CONFIG, "GPUCfg");
		fsSetPathForResourceDir(pSystemFileIO, RM_CONTENT, RD_TEXTURES, "Textures");
		fsSetPathForResourceDir(pSystemFileIO, RM_CONTENT, RD_MESHES, "Meshes");
		fsSetPathForResourceDir(pSystemFileIO, RM_CONTENT, RD_FONTS, "Fonts");
		fsSetPathForResourceDir(pSystemFileIO, RM_CONTENT, RD_SCRIPTS, "Scripts");
		fsSetPathForResourceDir(pSystemFileIO, RM_DEBUG, RD_SCREENSHOTS, "Screenshots");

		/************************************************************************/
		// 01 Init Raytracing
		/************************************************************************/
		RendererDesc settings = {};
		settings.mShaderTarget = SHADER_TARGET_6_3;
		initRenderer(GetName(), &settings, &pRenderer);

		gRaytracingSupported = pRenderer->pGpu->mSettings.mRaytracingSupported;
		gRayQuerySupported = pRenderer->pGpu->mSettings.mRayQuerySupported;
		gRayPipelineSupported = pRenderer->pGpu->mSettings.mRayPipelineSupported;
		
		if (!gRaytracingSupported)
		{
			ShowUnsupportedMessage("GPU does not support hardware raytracing");
			return false;
		}

		initResourceLoaderInterface(pRenderer);

		QueueDesc queueDesc = {};
		queueDesc.mType = QUEUE_TYPE_GRAPHICS;
		queueDesc.mFlag = QUEUE_FLAG_INIT_MICROPROFILE;
		addQueue(pRenderer, &queueDesc, &pQueue);

		GpuCmdRingDesc cmdRingDesc = {};
		cmdRingDesc.pQueue = pQueue;
		cmdRingDesc.mPoolCount = gDataBufferCount;
		cmdRingDesc.mCmdPerPoolCount = 1;
		cmdRingDesc.mAddSyncPrimitives = true;
		addGpuCmdRing(pRenderer, &cmdRingDesc, &mCmdRing);

		addSemaphore(pRenderer, &pImageAcquiredSemaphore);

		// Load fonts
		FontDesc font = {};
		font.pFontPath = "TitilliumText/TitilliumText-Bold.otf";
		fntDefineFonts(&font, 1, &gFontID);

		FontSystemDesc fontRenderDesc = {};
		fontRenderDesc.pRenderer = pRenderer;
		if (!initFontSystem(&fontRenderDesc))
			return false; // report?

		// Initialize Forge User Interface Rendering
		UserInterfaceDesc uiRenderDesc = {};
		uiRenderDesc.pRenderer = pRenderer;
		initUserInterface(&uiRenderDesc);

		const char* ppGpuProfilerName[1] = { "Graphics" };

		// Initialize micro profiler and its UI.
		ProfilerDesc profiler = {};
		profiler.pRenderer = pRenderer;
		profiler.ppQueues = &pQueue;
		profiler.ppProfilerNames = ppGpuProfilerName;
		profiler.pProfileTokens = &gGpuProfileToken;
		profiler.mGpuProfilerCount = 1;
		profiler.mWidthUI = mSettings.mWidth;
		profiler.mHeightUI = mSettings.mHeight;
		initProfiler(&profiler);

		/************************************************************************/
		// GUI
		/************************************************************************/
		UIComponentDesc guiDesc = {};
		guiDesc.mStartPosition = vec2(mSettings.mWidth * 0.01f, mSettings.mHeight * 0.15f);
		uiCreateComponent(GetName(), &guiDesc, &pGuiWindow);

		static const char* testScripts[] = { "Test_RaytracingTechnique.lua" };
		const uint32_t numScripts = TF_ARRAY_COUNT(testScripts);
		LuaScriptDesc scriptDescs[numScripts] = {};
		for (uint32_t i = 0; i < numScripts; ++i)
			scriptDescs[i].pScriptFileName = testScripts[i];
		luaDefineScripts(scriptDescs, numScripts);

		static const char* raytracingOptions[] = { "Ray Query", "Ray Pipeline" };
		DropdownWidget raytracingDropdown;
		raytracingDropdown.mCount = TF_ARRAY_COUNT(raytracingOptions);
		raytracingDropdown.pNames = raytracingOptions;
		raytracingDropdown.pData = &gRaytracingTechnique;
		UIWidget* widget = uiCreateComponentWidget(pGuiWindow, "Raytracing Technique", &raytracingDropdown, WIDGET_TYPE_DROPDOWN);
		luaRegisterWidget(widget);

		LabelWidget notSupportedLabel;
		uiCreateDynamicWidgets(&mDynamicWidgets[0], "Raytracing technique is not supported on this GPU", &notSupportedLabel, WIDGET_TYPE_LABEL);

		if (gRaytracingSupported)
		{
			SliderFloatWidget lightDirXSlider;
			lightDirXSlider.pData = &mLightDirection.x;
			lightDirXSlider.mMin = -2.0f;
			lightDirXSlider.mMax = 2.0f;
			lightDirXSlider.mStep = 0.001f;
			luaRegisterWidget(uiCreateDynamicWidgets(&mDynamicWidgets[1], "Light Direction X", &lightDirXSlider, WIDGET_TYPE_SLIDER_FLOAT));

			SliderFloatWidget lightDirYSlider;
			lightDirYSlider.pData = &mLightDirection.y;
			lightDirYSlider.mMin = -2.0f;
			lightDirYSlider.mMax = 2.0f;
			lightDirYSlider.mStep = 0.001f;
			luaRegisterWidget(uiCreateDynamicWidgets(&mDynamicWidgets[1], "Light Direction Y", &lightDirYSlider, WIDGET_TYPE_SLIDER_FLOAT));

			SliderFloatWidget lightDirZSlider;
			lightDirZSlider.pData = &mLightDirection.z;
			lightDirZSlider.mMin = -2.0f;
			lightDirZSlider.mMax = 2.0f;
			lightDirZSlider.mStep = 0.001f;
			luaRegisterWidget(uiCreateDynamicWidgets(&mDynamicWidgets[1], "Light Direction Z", &lightDirZSlider, WIDGET_TYPE_SLIDER_FLOAT));

			if (!(gRayQuerySupported && gRayPipelineSupported))
			{
				gRaytracingTechnique = !gRayQuerySupported ? RAY_PIPELINE : RAY_QUERY;
			}
			/************************************************************************/
			/************************************************************************/
			SamplerDesc samplerDesc = { FILTER_NEAREST,
							FILTER_NEAREST,
							MIPMAP_MODE_NEAREST,
							ADDRESS_MODE_CLAMP_TO_EDGE,
							ADDRESS_MODE_CLAMP_TO_EDGE,
							ADDRESS_MODE_CLAMP_TO_EDGE };
			addSampler(pRenderer, &samplerDesc, &pSampler);

			if (!initSponza())
				return false;

			/************************************************************************/
			// Raytracing setup
			/************************************************************************/
			initRaytracing(pRenderer, &pRaytracing);

			/************************************************************************/
			// 02 Creation Acceleration Structure
			/************************************************************************/
			AccelerationStructureDesc asDesc = {};
			AccelerationStructureGeometryDesc geomDesc = {};
			geomDesc.mFlags = ACCELERATION_STRUCTURE_GEOMETRY_FLAG_OPAQUE;
			geomDesc.pVertexBuffer = SponzaProp.pGeom->pVertexBuffers[0];
			geomDesc.mVertexCount = (uint32_t)SponzaProp.pGeom->mVertexCount;
			geomDesc.mVertexStride = SponzaProp.pGeom->mVertexStrides[0];
			geomDesc.mVertexFormat = TinyImageFormat_R32G32B32_SFLOAT;
			geomDesc.pIndexBuffer = SponzaProp.pGeom->pIndexBuffer;
			geomDesc.mIndexCount = (uint32_t)SponzaProp.pGeom->mIndexCount;
			geomDesc.mIndexType = INDEX_TYPE_UINT32;

			asDesc.mBottom.mDescCount = 1;
			asDesc.mBottom.pGeometryDescs = &geomDesc;
			asDesc.mType = ACCELERATION_STRUCTURE_TYPE_BOTTOM;
			asDesc.mFlags = ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
			addAccelerationStructure(pRaytracing, &asDesc, &pSponzaBottomAS);

			// The transformation matrices for the instances
			mat4 transformation = mat4::identity(); // Identity

			//Construct descriptions for Acceleration Structures Instances
			AccelerationStructureInstanceDesc instanceDesc = {};
			instanceDesc.mFlags = ACCELERATION_STRUCTURE_INSTANCE_FLAG_NONE;
			instanceDesc.mInstanceContributionToHitGroupIndex = 0;
			instanceDesc.mInstanceID = 0;
			instanceDesc.mInstanceMask = 1;
			memcpy(instanceDesc.mTransform, &transformation, sizeof(float[12]));
			instanceDesc.pBottomAS = pSponzaBottomAS;

			asDesc = {};
			asDesc.mType = ACCELERATION_STRUCTURE_TYPE_TOP;
			asDesc.mTop.mDescCount = 1;
			asDesc.mTop.pInstanceDescs = &instanceDesc;
			addAccelerationStructure(pRaytracing, &asDesc, &pSponzaAS);

			GpuCmdRingElement elem = getNextGpuCmdRingElement(&mCmdRing, true, 1);
			resetCmdPool(pRenderer, elem.pCmdPool);

			// Build Acceleration Structures
			RaytracingBuildASDesc buildASDesc = {};
			buildASDesc.pAccelerationStructure = pSponzaBottomAS;
			buildASDesc.mIssueRWBarrier = true;
			beginCmd(elem.pCmds[0]);
			cmdBuildAccelerationStructure(elem.pCmds[0], pRaytracing, &buildASDesc);

			buildASDesc = {};
			buildASDesc.pAccelerationStructure = pSponzaAS;
			cmdBuildAccelerationStructure(elem.pCmds[0], pRaytracing, &buildASDesc);

			endCmd(elem.pCmds[0]);

			QueueSubmitDesc submitDesc = {};
			submitDesc.mCmdCount = 1;
			submitDesc.ppCmds = elem.pCmds;
			submitDesc.pSignalFence = elem.pFence;
			submitDesc.mSubmitDone = true;
			queueSubmit(pQueue, &submitDesc);
			waitForFences(pRenderer, 1, &elem.pFence);

			removeAccelerationStructureScratch(pRaytracing, pSponzaBottomAS);
			removeAccelerationStructureScratch(pRaytracing, pSponzaAS);

			samplerDesc = { FILTER_LINEAR,       FILTER_LINEAR,       MIPMAP_MODE_LINEAR,
										ADDRESS_MODE_REPEAT, ADDRESS_MODE_REPEAT, ADDRESS_MODE_REPEAT };
			addSampler(pRenderer, &samplerDesc, &pLinearSampler);
			/************************************************************************/
			// 04 - Create Shader Binding Table to connect Pipeline with Acceleration Structure
			/************************************************************************/
			BufferLoadDesc ubDesc = {};
			ubDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_UNIFORM_BUFFER;
			ubDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_CPU_TO_GPU;
			ubDesc.mDesc.mFlags = BUFFER_CREATION_FLAG_PERSISTENT_MAP_BIT;
			ubDesc.mDesc.mSize = sizeof(ShadersConfigBlock);
			for (uint32_t i = 0; i < gDataBufferCount; i++)
			{
				ubDesc.ppBuffer = &pRayGenConfigBuffer[i];
				addResource(&ubDesc, NULL);
			}

#if USE_DENOISER
			addSSVGFDenoiser(pRenderer, &pDenoiser);
#endif
		}

		InputSystemDesc inputDesc = {};
		inputDesc.pRenderer = pRenderer;
		inputDesc.pWindow = pWindow;
		inputDesc.pJoystickTexture = "circlepad.tex";
		if (!initInputSystem(&inputDesc))
			return false;

		CameraMotionParameters cmp{ 200.0f, 250.0f, 300.0f };
		vec3                   camPos{ 100.0f, 300.0f, 0.0f };
		vec3                   lookAt{ 0, 340, 0 };

		pCameraController = initFpsCameraController(camPos, lookAt);

		pCameraController->setMotionParameters(cmp);

		// App Actions
		InputActionDesc actionDesc = {DefaultInputActions::DUMP_PROFILE_DATA, [](InputActionContext* ctx) {  dumpProfileData(((Renderer*)ctx->pUserData)->pName); return true; }, pRenderer};
		addInputAction(&actionDesc);
		actionDesc = {DefaultInputActions::TOGGLE_FULLSCREEN, [](InputActionContext* ctx) {
			WindowDesc* winDesc = ((IApp*)ctx->pUserData)->pWindow;
			if(winDesc->fullScreen)
				winDesc->borderlessWindow ? setBorderless(winDesc, getRectWidth(&winDesc->clientRect), getRectHeight(&winDesc->clientRect)) : setWindowed(winDesc, getRectWidth(&winDesc->clientRect), getRectHeight(&winDesc->clientRect));
			else
				setFullscreen(winDesc);
			return true;
		}, this};
		addInputAction(&actionDesc);
		actionDesc = {DefaultInputActions::EXIT, [](InputActionContext* ctx) { requestShutdown(); return true; }};
		addInputAction(&actionDesc);
		InputActionCallback onUIInput = [](InputActionContext* ctx)
		{
			if (ctx->mActionId > UISystemInputActions::UI_ACTION_START_ID_)
			{
				uiOnInput(ctx->mActionId, ctx->mBool, ctx->pPosition, &ctx->mFloat2);
			}
			return true;
		};

		typedef bool(*CameraInputHandler)(InputActionContext* ctx, uint32_t index);
		static CameraInputHandler onCameraInput = [](InputActionContext* ctx, uint32_t index)
		{
			if (*(ctx->pCaptured))
			{
				float2 delta = uiIsFocused() ? float2(0.f, 0.f) : ctx->mFloat2;
				index ? pCameraController->onRotate(delta) : pCameraController->onMove(delta);
			}
			return true;
		};
		actionDesc = {DefaultInputActions::CAPTURE_INPUT, [](InputActionContext* ctx) {setEnableCaptureInput(!uiIsFocused() && INPUT_ACTION_PHASE_CANCELED != ctx->mPhase);	return true; }, NULL};
		addInputAction(&actionDesc);
		actionDesc = {DefaultInputActions::ROTATE_CAMERA, [](InputActionContext* ctx) { return onCameraInput(ctx, 1); }, NULL};
		addInputAction(&actionDesc);
		actionDesc = {DefaultInputActions::TRANSLATE_CAMERA, [](InputActionContext* ctx) { return onCameraInput(ctx, 0); }, NULL};
		addInputAction(&actionDesc);
		actionDesc = {DefaultInputActions::RESET_CAMERA, [](InputActionContext* ctx) { if (!uiWantTextInput()) pCameraController->resetView(); return true; }};
		addInputAction(&actionDesc);
		GlobalInputActionDesc globalInputActionDesc = {GlobalInputActionDesc::ANY_BUTTON_ACTION, onUIInput, this};
		setGlobalInputAction(&globalInputActionDesc);

		mFrameIdx = 0;

		waitForAllResourceLoads();

		return true;
	}

	void Exit()
	{
		uiDestroyDynamicWidgets(&mDynamicWidgets[0]);
		uiDestroyDynamicWidgets(&mDynamicWidgets[1]);

		exitInputSystem();

		exitCameraController(pCameraController);

		exitProfiler();

		exitUserInterface();

		exitFontSystem();

		if (gRaytracingSupported)
		{
#if USE_DENOISER
			removeSSVGFDenoiser(pDenoiser);
#endif

			exitSponza();

			removeSampler(pRenderer, pLinearSampler);

			for (uint32_t i = 0; i < gDataBufferCount; i++)
			{
				removeResource(pRayGenConfigBuffer[i]);
			}

			removeAccelerationStructure(pRaytracing, pSponzaAS);
			removeAccelerationStructure(pRaytracing, pSponzaBottomAS);
			removeRaytracing(pRenderer, pRaytracing);

			removeSampler(pRenderer, pSampler);
		}

		removeSemaphore(pRenderer, pImageAcquiredSemaphore);
		removeGpuCmdRing(pRenderer, &mCmdRing);
		removeQueue(pRenderer, pQueue);
		exitResourceLoaderInterface(pRenderer);
		exitRenderer(pRenderer);
		pRenderer = NULL;
	}

	bool Load(ReloadDesc* pReloadDesc)
	{
		mPathTracingData = {};
		mFrameIdx = 0;

		if (pReloadDesc->mType & (RELOAD_TYPE_RESIZE | RELOAD_TYPE_RENDERTARGET))
		{
			if (!addSwapChain())
				return false;
		}

		if (gRaytracingSupported)
		{
			if (pReloadDesc->mType & RELOAD_TYPE_SHADER)
			{
				addShaders();
				addRootSignatures();
				addDescriptorSets();
			}

#if USE_DENOISER
			RenderTargetDesc rtDesc = {};
			rtDesc.mClearValue = { { FLT_MAX, 0, 0, 0 } };
			rtDesc.mWidth = mSettings.mWidth;
			rtDesc.mHeight = mSettings.mHeight;
			rtDesc.mDepth = 1;
			rtDesc.mSampleCount = SAMPLE_COUNT_1;
			rtDesc.mSampleQuality = 0;
			rtDesc.mArraySize = 1;
			rtDesc.mStartState = RESOURCE_STATE_SHADER_RESOURCE;

			rtDesc.mFormat = TinyImageFormat_R16G16B16A16_SFLOAT;
			addRenderTarget(pRenderer, &rtDesc, &pDepthNormalRenderTarget[0]);
			addRenderTarget(pRenderer, &rtDesc, &pDepthNormalRenderTarget[1]);

			rtDesc.mFormat = TinyImageFormat_R16G16_SFLOAT;
			rtDesc.mClearValue = { { 0, 0 } };
			addRenderTarget(pRenderer, &rtDesc, &pMotionVectorRenderTarget);

			rtDesc.mStartState = RESOURCE_STATE_DEPTH_WRITE;
			rtDesc.mFormat = TinyImageFormat_D32_SFLOAT;
			rtDesc.mClearValue = { { 0.0f, 0 } };
			rtDesc.mFlags = TEXTURE_CREATION_FLAG_ON_TILE;
			addRenderTarget(pRenderer, &rtDesc, &pDepthRenderTarget);
#endif

			if (pReloadDesc->mType & RELOAD_TYPE_RESIZE)
			{
				TextureDesc uavDesc = {};
				uavDesc.mArraySize = 1;
				uavDesc.mDepth = 1;
				uavDesc.mFormat = TinyImageFormat_R16G16B16A16_SFLOAT;
				uavDesc.mHeight = mSettings.mHeight;
				uavDesc.mMipLevels = 1;
				uavDesc.mSampleCount = SAMPLE_COUNT_1;
				uavDesc.mStartState = RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
				uavDesc.mDescriptors = DESCRIPTOR_TYPE_TEXTURE | DESCRIPTOR_TYPE_RW_TEXTURE;
				uavDesc.mWidth = mSettings.mWidth;
				uavDesc.pName = "gOutput";
				TextureLoadDesc loadDesc = {};
				loadDesc.pDesc = &uavDesc;
				loadDesc.ppTexture = &pComputeOutput;
				addResource(&loadDesc, NULL);

#if USE_DENOISER
				uavDesc.mFormat = TinyImageFormat_B10G10R10A2_UNORM;
				loadDesc.ppTexture = &pAlbedoTexture;
				addResource(&loadDesc, NULL);
#endif
			}

			if (pReloadDesc->mType & (RELOAD_TYPE_SHADER | RELOAD_TYPE_RENDERTARGET))
			{
				addPipelines();
			}

			prepareDescriptorSets();
		}

		UserInterfaceLoadDesc uiLoad = {};
		uiLoad.mColorFormat = pSwapChain->ppRenderTargets[0]->mFormat;
		uiLoad.mHeight = mSettings.mHeight;
		uiLoad.mWidth = mSettings.mWidth;
		uiLoad.mLoadType = pReloadDesc->mType;
		loadUserInterface(&uiLoad);

		FontSystemLoadDesc fontLoad = {};
		fontLoad.mColorFormat = pSwapChain->ppRenderTargets[0]->mFormat;
		fontLoad.mHeight = mSettings.mHeight;
		fontLoad.mWidth = mSettings.mWidth;
		fontLoad.mLoadType = pReloadDesc->mType;
		loadFontSystem(&fontLoad);

		initScreenshotInterface(pRenderer, pQueue);

		return true;
	}

	void Unload(ReloadDesc* pReloadDesc)
	{
        waitQueueIdle(pQueue);

		unloadFontSystem(pReloadDesc->mType);
		unloadUserInterface(pReloadDesc->mType);

		if (pReloadDesc->mType & (RELOAD_TYPE_RESIZE | RELOAD_TYPE_RENDERTARGET))
		{
			removeSwapChain(pRenderer, pSwapChain);
		}

		if (gRaytracingSupported)
		{
			if (pReloadDesc->mType & (RELOAD_TYPE_SHADER | RELOAD_TYPE_RENDERTARGET))
			{
				removePipelines();
			}

			if (pReloadDesc->mType & (RELOAD_TYPE_RESIZE | RELOAD_TYPE_RENDERTARGET))
			{
#if USE_DENOISER
				removeRenderTarget(pRenderer, pMotionVectorRenderTarget);
				removeRenderTarget(pRenderer, pDepthNormalRenderTarget[0]);
				removeRenderTarget(pRenderer, pDepthNormalRenderTarget[1]);
				removeRenderTarget(pRenderer, pDepthRenderTarget);
#endif
			}

			if (pReloadDesc->mType & RELOAD_TYPE_RESIZE)
			{
				removeResource(pComputeOutput);
#if USE_DENOISER
				removeResource(pAlbedoTexture);
#endif
			}

			if (pReloadDesc->mType & RELOAD_TYPE_SHADER)
			{
				removeDescriptorSets();
				removeRootSignatures();
				removeShaders();
			}
		}

		exitScreenshotInterface();
	}

	void Update(float deltaTime)
	{
        PROFILER_SET_CPU_SCOPE("Cpu Profile", "update", 0x222222);

		updateInputSystem(deltaTime, mSettings.mWidth, mSettings.mHeight);

		pCameraController->update(deltaTime);

		static uint32_t prevRaytracingTechnique = UINT32_MAX;
		if (gRaytracingTechnique != prevRaytracingTechnique)
		{
			mFrameIdx = 0;
			prevRaytracingTechnique = gRaytracingTechnique;
			mPathTracingData = {};

			uiHideDynamicWidgets(&mDynamicWidgets[0], pGuiWindow);
			uiHideDynamicWidgets(&mDynamicWidgets[1], pGuiWindow);

			bool raytracingTechniqueSupported = !((!gRayQuerySupported && (RAY_QUERY == gRaytracingTechnique)) ||
				(!gRayPipelineSupported && (RAY_PIPELINE == gRaytracingTechnique)));
			uiShowDynamicWidgets(&mDynamicWidgets[raytracingTechniqueSupported], pGuiWindow);
			uiHideDynamicWidgets(&mDynamicWidgets[!raytracingTechniqueSupported], pGuiWindow);
		}
	}

	void Draw()
	{
		if (pSwapChain->mEnableVsync != mSettings.mVSyncEnabled)
		{
			waitQueueIdle(pQueue);
			::toggleVSync(pRenderer, &pSwapChain);
		}

		PROFILER_SET_CPU_SCOPE("Cpu Profile", "draw", 0xffffff);

		uint32_t swapchainImageIndex;
		acquireNextImage(pRenderer, pSwapChain, pImageAcquiredSemaphore, NULL, &swapchainImageIndex);

		GpuCmdRingElement elem = getNextGpuCmdRingElement(&mCmdRing, true, 1);
		FenceStatus fenceStatus = {};
		getFenceStatus(pRenderer, elem.pFence, &fenceStatus);
		if (fenceStatus == FENCE_STATUS_INCOMPLETE)
			waitForFences(pRenderer, 1, &elem.pFence);

		resetCmdPool(pRenderer, elem.pCmdPool);

		Cmd* pCmd = elem.pCmds[0];
		beginCmd(pCmd);
		cmdBeginGpuFrameProfile(pCmd, gGpuProfileToken);

		RenderTarget* pRenderTarget = pSwapChain->ppRenderTargets[swapchainImageIndex];

		bool raytracingTechniqueSupported = !((!gRayQuerySupported && (RAY_QUERY == gRaytracingTechnique)) ||
			(!gRayPipelineSupported && (RAY_PIPELINE == gRaytracingTechnique)));

		if (raytracingTechniqueSupported)
		{
			mat4 viewMat = pCameraController->getViewMatrix();

			const float aspectInverse = (float)mSettings.mHeight / (float)mSettings.mWidth;
			const float horizontalFOV = PI / 2.0f;
			const float nearPlane = 0.1f;
			const float farPlane = 6000.f;
			mat4 projMat = mat4::perspectiveLH_ReverseZ(horizontalFOV, aspectInverse, nearPlane, farPlane);
			mat4 projectView = projMat * viewMat;

			bool cameraMoved = memcmp(&projectView, &mPathTracingData.mHistoryProjView, sizeof(mat4)) != 0;
			bool lightMoved = memcmp(&mLightDirection, &mPathTracingData.mHistoryLightDirection, sizeof(float3)) != 0; //-V1014

#if USE_DENOISER
			if (lightMoved)
			{
				clearSSVGFDenoiserTemporalHistory(pDenoiser);
			}
#else
			if (cameraMoved || lightMoved)
			{
				mPathTracingData.mFrameIndex = 0;
				mPathTracingData.mHaltonIndex = 0;
			}
#endif
			if (cameraMoved)
			{
				mPathTracingData.mLastCameraMoveFrame = mPathTracingData.mFrameIndex;
			}

			ShadersConfigBlock cb;
			cb.mCameraToWorld = inverse(viewMat);
			cb.mProjNear = nearPlane;
			cb.mProjFarMinusNear = farPlane - nearPlane;
			cb.mZ1PlaneSize = float2(1.0f / projMat.getElem(0, 0), 1.0f / projMat.getElem(1, 1));
			cb.mLightDirection = v3ToF3(normalize(f3Tov3(mLightDirection)));

			cb.mRandomSeed = randomFloat01();

			// Loop through the first 16 items in the Halton sequence.
			// The Halton sequence takes one-based indices.
			cb.mSubpixelJitter = float2(haltonSequence(mPathTracingData.mHaltonIndex + 1, 2),
				haltonSequence(mPathTracingData.mHaltonIndex + 1, 3));

			cb.mFrameIndex = mPathTracingData.mFrameIndex;

			cb.mFramesSinceCameraMove = mPathTracingData.mFrameIndex - mPathTracingData.mLastCameraMoveFrame;
			cb.mWidth = mSettings.mWidth;
			cb.mHeight = mSettings.mHeight;
			cb.mWorldToCamera = viewMat;
			cb.mCameraToProjection = projMat;
			cb.mWorldToProjectionPrevious = mPathTracingData.mHistoryProjView;
			cb.mRtInvSize = float2(1.0f / mSettings.mWidth, 1.0f / mSettings.mHeight);

			BufferUpdateDesc bufferUpdate = { pRayGenConfigBuffer[mFrameIdx] };
			beginUpdateResource(&bufferUpdate);
			memcpy(bufferUpdate.pMappedData, &cb, sizeof(cb));
			endUpdateResource(&bufferUpdate);

			mPathTracingData.mHistoryProjView = projectView;
			mPathTracingData.mHistoryLightDirection = mLightDirection;
			mPathTracingData.mFrameIndex += 1;
			mPathTracingData.mHaltonIndex = (mPathTracingData.mHaltonIndex + 1) % 16;

#if USE_DENOISER
			RenderTarget* depthNormalTarget = pDepthNormalRenderTarget[mPathTracingData.mFrameIndex & 0x1];

			RenderTargetBarrier barriers[] = {
				{ depthNormalTarget, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_RENDER_TARGET },
				{ pMotionVectorRenderTarget, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_RENDER_TARGET },
			};
			cmdResourceBarrier(pCmd, 0, NULL, 0, NULL, 2, barriers);

			RenderTarget* denoiserRTs[] = { depthNormalTarget, pMotionVectorRenderTarget };
			LoadActionsDesc loadActions = {};
			loadActions.mLoadActionsColor[0] = LOAD_ACTION_CLEAR;
			loadActions.mClearColorValues[0] = { { FLT_MAX, 0, 0, 0 } };
			loadActions.mLoadActionsColor[1] = LOAD_ACTION_CLEAR;
			loadActions.mClearColorValues[1] = { { 0, 0, 0, 0 } };
			loadActions.mLoadActionDepth = LOAD_ACTION_CLEAR;
			loadActions.mClearDepth = { { 0.f } };

			cmdBeginGpuTimestampQuery(pCmd, gGpuProfileToken, "Generate Denoiser Inputs");
			cmdBindRenderTargets(pCmd, 2, denoiserRTs, pDepthRenderTarget, &loadActions, NULL, NULL, 0, 0);
			cmdSetViewport(pCmd, 0.0f, 0.0f, (float)pDepthRenderTarget->mWidth, (float)pDepthRenderTarget->mHeight, 0.0f, 1.0f);
			cmdSetScissor(pCmd, 0, 0, pDepthRenderTarget->mWidth, pDepthRenderTarget->mHeight);

			cmdBindPipeline(pCmd, pDenoiserInputsPipeline);

			cmdBindDescriptorSet(pCmd, mFrameIdx, pDenoiserInputsDescriptorSet);

			cmdBindVertexBuffer(pCmd, 2, SponzaProp.pGeom->pVertexBuffers, SponzaProp.pGeom->mVertexStrides, NULL);

			cmdBindIndexBuffer(pCmd, SponzaProp.pGeom->pIndexBuffer, 0, (IndexType)SponzaProp.pGeom->mIndexType);
			cmdDrawIndexed(pCmd, SponzaProp.pGeom->mIndexCount, 0, 0);

			cmdBindRenderTargets(pCmd, 0, NULL, NULL, NULL, NULL, NULL, 0, 0);

			barriers[0] = { depthNormalTarget, RESOURCE_STATE_RENDER_TARGET, RESOURCE_STATE_SHADER_RESOURCE };
			barriers[1] = { pMotionVectorRenderTarget, RESOURCE_STATE_RENDER_TARGET, RESOURCE_STATE_SHADER_RESOURCE };
			cmdResourceBarrier(pCmd, 0, NULL, 0, NULL, 2, barriers);

			cmdEndGpuTimestampQuery(pCmd, gGpuProfileToken);
#endif
			/************************************************************************/
			// Transition UAV texture so raytracing shader can write to it
			/************************************************************************/
			cmdBeginGpuTimestampQuery(pCmd, gGpuProfileToken, "Path Trace Scene");
			TextureBarrier uavBarriers[] =
			{
				{ pComputeOutput, RESOURCE_STATE_PIXEL_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS },
			};
			cmdResourceBarrier(pCmd, 0, NULL, TF_ARRAY_COUNT(uavBarriers), uavBarriers, 0, NULL);
			/************************************************************************/
			// Perform raytracing
			/************************************************************************/
			cmdBindPipeline(pCmd, pPipeline[gRaytracingTechnique]);

			cmdBindDescriptorSet(pCmd, 0, pDescriptorSetRaytracing[gRaytracingTechnique]);
			cmdBindDescriptorSet(pCmd, mFrameIdx, pDescriptorSetUniforms[gRaytracingTechnique]);

			if (RAY_QUERY == gRaytracingTechnique)
			{
				const uint32_t* numThreads = pShaderRayQuery->mNumThreadsPerGroup;
				uint32_t groupX = round_up(mSettings.mWidth, numThreads[0]) / numThreads[0];
				uint32_t groupY = round_up(mSettings.mHeight, numThreads[1]) / numThreads[1];
				cmdDispatch(pCmd, groupX, groupY, 1);
			}
			else
			{
				RaytracingDispatchDesc dispatchDesc = {};
				dispatchDesc.mHeight = mSettings.mHeight;
				dispatchDesc.mWidth = mSettings.mWidth;
				dispatchDesc.pShaderTable = pShaderTable;
				cmdDispatchRays(pCmd, pRaytracing, &dispatchDesc);
			}
			/************************************************************************/
			// Transition UAV to be used as source and swapchain as destination in copy operation
			/************************************************************************/
			TextureBarrier copyBarriers[] = {
				{ pComputeOutput, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_PIXEL_SHADER_RESOURCE },
			};
			RenderTargetBarrier rtCopyBarriers[] = {
				{ pRenderTarget, RESOURCE_STATE_PRESENT, RESOURCE_STATE_RENDER_TARGET },
			};
			cmdResourceBarrier(pCmd, 0, NULL, 1, copyBarriers, 1, rtCopyBarriers);

#if USE_DENOISER
			Texture* denoisedTexture = NULL;
			cmdSSVGFDenoise(pCmd, pDenoiser,
				pComputeOutput,
				pMotionVectorRenderTarget->pTexture,
				pDepthNormalRenderTarget[mPathTracingData.mFrameIndex & 0x1]->pTexture,
				pDepthNormalRenderTarget[(mPathTracingData.mFrameIndex + 1) & 0x1]->pTexture, &denoisedTexture);

			DescriptorData params[1] = {};
			params[0].pName = "uTex0";
			params[0].ppTextures = &denoisedTexture;
			updateDescriptorSet(pRenderer, mFrameIdx, pDescriptorSetTexture, 1, params);

			removeResource(denoisedTexture);
#endif

			cmdEndGpuTimestampQuery(pCmd, gGpuProfileToken);
		}
		else
		{
			RenderTargetBarrier rtCopyBarriers[] = {
				{ pRenderTarget, RESOURCE_STATE_PRESENT, RESOURCE_STATE_RENDER_TARGET },
			};
			cmdResourceBarrier(pCmd, 0, NULL, 0, NULL, 1, rtCopyBarriers);
		}
		/************************************************************************/
		// Present to screen
		/************************************************************************/
		LoadActionsDesc loadActions = {};
		loadActions.mLoadActionsColor[0] = LOAD_ACTION_CLEAR;
		loadActions.mClearColorValues[0] = pRenderTarget->mClearValue;
		cmdBindRenderTargets(pCmd, 1, &pRenderTarget, NULL, &loadActions, NULL, NULL, -1, -1);
		cmdSetViewport(pCmd, 0.0f, 0.0f, (float)mSettings.mWidth, (float)mSettings.mHeight, 0.0f, 1.0f);
		cmdSetScissor(pCmd, 0, 0, mSettings.mWidth, mSettings.mHeight);

		if (raytracingTechniqueSupported)
		{
			/************************************************************************/
			// Perform copy
			/************************************************************************/
			cmdBeginGpuTimestampQuery(pCmd, gGpuProfileToken, "Render result");
			// Draw computed results
			cmdBindPipeline(pCmd, pDisplayTexturePipeline);
			cmdBindDescriptorSet(pCmd, mFrameIdx, pDescriptorSetTexture);
			cmdDraw(pCmd, 3, 0);
			cmdEndGpuTimestampQuery(pCmd, gGpuProfileToken);
        }

		cmdBeginDebugMarker(pCmd, 0, 1, 0, "Draw UI");

		FontDrawDesc frameTimeDraw;
		frameTimeDraw.mFontColor = 0xff0080ff;
		frameTimeDraw.mFontSize = 18.0f;
		frameTimeDraw.mFontID = gFontID;
        float2 txtSize = cmdDrawCpuProfile(pCmd, float2(8.0f, 15.0f), &frameTimeDraw);
        cmdDrawGpuProfile(pCmd, float2(8.f, txtSize.y + 75.f), gGpuProfileToken, &frameTimeDraw);

		cmdDrawUserInterface(pCmd);
		cmdBindRenderTargets(pCmd, 0, NULL, NULL, NULL, NULL, NULL, -1, -1);

		RenderTargetBarrier presentBarrier = { pRenderTarget, RESOURCE_STATE_RENDER_TARGET, RESOURCE_STATE_PRESENT };
		cmdResourceBarrier(pCmd, 0, NULL, 0, NULL, 1, &presentBarrier);

		cmdEndGpuFrameProfile(pCmd, gGpuProfileToken);

		endCmd(pCmd);

		FlushResourceUpdateDesc flushUpdateDesc = {};
		flushUpdateDesc.mNodeIndex = 0;
		flushResourceUpdates(&flushUpdateDesc);
		Semaphore* waitSemaphores[2] = { flushUpdateDesc.pOutSubmittedSemaphore, pImageAcquiredSemaphore };

		QueueSubmitDesc submitDesc = {};
		submitDesc.mCmdCount = 1;
		submitDesc.mSignalSemaphoreCount = 1;
		submitDesc.mWaitSemaphoreCount = TF_ARRAY_COUNT(waitSemaphores);
		submitDesc.ppCmds = &pCmd;
		submitDesc.ppSignalSemaphores = &elem.pSemaphore;
		submitDesc.ppWaitSemaphores = waitSemaphores;
		submitDesc.pSignalFence = elem.pFence;
		queueSubmit(pQueue, &submitDesc);
		QueuePresentDesc presentDesc = {};
		presentDesc.mIndex = swapchainImageIndex;
		presentDesc.mWaitSemaphoreCount = 1;
		presentDesc.ppWaitSemaphores = &elem.pSemaphore;
		presentDesc.pSwapChain = pSwapChain;
		presentDesc.mSubmitDone = true;
		queuePresent(pQueue, &presentDesc);
		flipProfiler();

		mFrameIdx = (mFrameIdx + 1) % gDataBufferCount;
		/************************************************************************/
		/************************************************************************/
	}

	bool addSwapChain()
	{
		SwapChainDesc swapChainDesc = {};
		swapChainDesc.mColorClearValue = {};
		swapChainDesc.mEnableVsync = false;
		swapChainDesc.mHeight = mSettings.mHeight;
		swapChainDesc.mImageCount = getRecommendedSwapchainImageCount(pRenderer, &pWindow->handle);
		swapChainDesc.mWidth = mSettings.mWidth;
		swapChainDesc.ppPresentQueues = &pQueue;
		swapChainDesc.mPresentQueueCount = 1;
		swapChainDesc.mWindowHandle = pWindow->handle;
		swapChainDesc.mColorFormat = getSupportedSwapchainFormat(pRenderer, &swapChainDesc, COLOR_SPACE_SDR_SRGB);
		swapChainDesc.mColorSpace = COLOR_SPACE_SDR_SRGB;
		::addSwapChain(pRenderer, &swapChainDesc, &pSwapChain);

		return pSwapChain != NULL;
	}

	void addDescriptorSets()
	{
		DescriptorSetDesc setDesc = { pDisplayTextureSignature, DESCRIPTOR_UPDATE_FREQ_PER_FRAME, gDataBufferCount };
		addDescriptorSet(pRenderer, &setDesc, &pDescriptorSetTexture);

#if USE_DENOISER
		setDesc = { pDenoiserInputsRootSignature, DESCRIPTOR_UPDATE_FREQ_PER_FRAME, gDataBufferCount };
		addDescriptorSet(pRenderer, &setDesc, &pDenoiserInputsDescriptorSet);
#endif

		for (uint32_t t = 0; t < RAYTRACING_TECHNIQUE_COUNT; ++t)
		{
			if (!pRootSignature[t])
			{
				continue;
			}

			setDesc = { pRootSignature[t], DESCRIPTOR_UPDATE_FREQ_NONE, 1 };
			addDescriptorSet(pRenderer, &setDesc, &pDescriptorSetRaytracing[t]);
			setDesc = { pRootSignature[t], DESCRIPTOR_UPDATE_FREQ_PER_FRAME, gDataBufferCount };
			addDescriptorSet(pRenderer, &setDesc, &pDescriptorSetUniforms[t]);
		}
	}

	void removeDescriptorSets()
	{
#if USE_DENOISER
		removeDescriptorSet(pRenderer, pDenoiserInputsDescriptorSet);
#endif
		removeDescriptorSet(pRenderer, pDescriptorSetTexture);

		for (uint32_t t = 0; t < RAYTRACING_TECHNIQUE_COUNT; ++t)
		{
			if (!pRootSignature[t])
			{
				continue;
			}
			removeDescriptorSet(pRenderer, pDescriptorSetRaytracing[t]);
			removeDescriptorSet(pRenderer, pDescriptorSetUniforms[t]);
		}
	}

	void addRootSignatures()
	{
		const char* pStaticSamplers[] = { "uSampler0" };
		RootSignatureDesc rootDesc = {};
		rootDesc.mStaticSamplerCount = 1;
		rootDesc.ppStaticSamplerNames = pStaticSamplers;
		rootDesc.ppStaticSamplers = &pSampler;
		rootDesc.mShaderCount = 1;
		rootDesc.ppShaders = &pDisplayTextureShader;
		addRootSignature(pRenderer, &rootDesc, &pDisplayTextureSignature);

		pStaticSamplers[0] = "linearSampler";

		RootSignatureDesc signatureDesc = {};
		signatureDesc.ppStaticSamplerNames = pStaticSamplers;
		signatureDesc.ppStaticSamplers = &pLinearSampler;
		signatureDesc.mStaticSamplerCount = 1;
		if (gRayQuerySupported)
		{
			signatureDesc.ppShaders = &pShaderRayQuery;
			signatureDesc.mShaderCount = 1;
			addRootSignature(pRenderer, &signatureDesc, &pRootSignature[RAY_QUERY]);
		}
		if (gRayPipelineSupported)
		{
			Shader* pShaders[] = { pShaderRayGen, pShaderClosestHit, pShaderMiss, pShaderMissShadow };
			signatureDesc.ppShaders = pShaders;
			signatureDesc.mShaderCount = TF_ARRAY_COUNT(pShaders);
			addRootSignature(pRenderer, &signatureDesc, &pRootSignature[RAY_PIPELINE]);
			signatureDesc.ppShaders = NULL;
		}

#if USE_DENOISER
		RootSignatureDesc rootSignature = {};
		rootSignature.ppShaders = &pDenoiserInputsShader;
		rootSignature.mShaderCount = 1;
		addRootSignature(pRenderer, &rootSignature, &pDenoiserInputsRootSignature);
#endif
	}

	void removeRootSignatures()
	{
#if USE_DENOISER
		removeRootSignature(pRenderer, pDenoiserInputsRootSignature);
#endif
		for (uint32_t t = 0; t < RAYTRACING_TECHNIQUE_COUNT; ++t)
		{
			if (pRootSignature[t])
			{
				removeRootSignature(pRenderer, pRootSignature[t]);
				pRootSignature[t] = NULL;
			}
		}
		removeRootSignature(pRenderer, pDisplayTextureSignature);
	}

	void addShaders()
	{
		/************************************************************************/
		// Create Raytracing Shaders
		/************************************************************************/
		if (gRayQuerySupported)
		{
			ShaderLoadDesc desc = {};
			desc.mStages[0].pFileName = USE_DENOISER ? "RayQuery_USE_DENOISER.comp" : "RayQuery.comp";
			addShader(pRenderer, &desc, &pShaderRayQuery);
		}
		if (gRayPipelineSupported)
		{
			ShaderLoadDesc desc = {};
			desc.mStages[0].pFileName = "RayGen.rgen";
			desc.mStages[0].pEntryPointName = "rayGen";
			addShader(pRenderer, &desc, &pShaderRayGen);

			desc.mStages[0].pFileName = "ClosestHit.rchit";
			desc.mStages[0].pEntryPointName = "chs";
			addShader(pRenderer, &desc, &pShaderClosestHit);

			desc.mStages[0].pFileName = "Miss.rmiss";
			desc.mStages[0].pEntryPointName = "miss";
			addShader(pRenderer, &desc, &pShaderMiss);

			desc.mStages[0].pFileName = "MissShadow.rmiss";
			desc.mStages[0].pEntryPointName = "missShadow";
			addShader(pRenderer, &desc, &pShaderMissShadow);
		}

#if USE_DENOISER
		ShaderLoadDesc denoiserShader = {};
		denoiserShader.mStages[0].pFileName = "DenoiserInputsPass.vert";
		denoiserShader.mStages[1].pFileName = "DenoiserInputsPass.frag";
		addShader(pRenderer, &denoiserShader, &pDenoiserInputsShader);
#endif

		/************************************************************************/
		// Blit texture
		/************************************************************************/
		const char* displayTextureVertShader[2] =
		{
			"DisplayTexture.vert",
			"DisplayTexture_USE_DENOISER.vert"
		};

		const char* displayTextureFragShader[2] =
		{
			"DisplayTexture.frag",
			"DisplayTexture_USE_DENOISER.frag"
		};

		ShaderLoadDesc displayShader = {};
		displayShader.mStages[0].pFileName = displayTextureVertShader[USE_DENOISER];
		displayShader.mStages[1].pFileName = displayTextureFragShader[USE_DENOISER];
		addShader(pRenderer, &displayShader, &pDisplayTextureShader);
	}

	void removeShaders()
	{
#if USE_DENOISER
		removeShader(pRenderer, pDenoiserInputsShader);
#endif
		removeShader(pRenderer, pDisplayTextureShader);

		if (gRayQuerySupported)
		{
			removeShader(pRenderer, pShaderRayQuery);
		}
		if (gRayPipelineSupported)
		{
			removeShader(pRenderer, pShaderRayGen);
			removeShader(pRenderer, pShaderClosestHit);
			removeShader(pRenderer, pShaderMiss);
			removeShader(pRenderer, pShaderMissShadow);
		}
	}

	void addPipelines()
	{
		/************************************************************************/
		//  Create Raytracing Pipelines
		/************************************************************************/
		if (gRayQuerySupported)
		{
			PipelineDesc rtPipelineDesc = {};
			rtPipelineDesc.mType = PIPELINE_TYPE_COMPUTE;
			ComputePipelineDesc& pipelineDesc = rtPipelineDesc.mComputeDesc;
			pipelineDesc.pRootSignature = pRootSignature[RAY_QUERY];
			pipelineDesc.pShaderProgram = pShaderRayQuery;
			addPipeline(pRenderer, &rtPipelineDesc, &pPipeline[RAY_QUERY]);
		}
		if (gRayPipelineSupported)
		{
			RaytracingHitGroup hitGroups[2] = {};
			hitGroups[0].pClosestHitShader = pShaderClosestHit;
			hitGroups[0].pHitGroupName = "hitGroup";

			hitGroups[1].pHitGroupName = "missHitGroup";

			Shader* pMissShaders[] = { pShaderMiss, pShaderMissShadow };
			PipelineDesc rtPipelineDesc = {};
			rtPipelineDesc.mType = PIPELINE_TYPE_RAYTRACING;
			RaytracingPipelineDesc& pipelineDesc = rtPipelineDesc.mRaytracingDesc;
			pipelineDesc.mAttributeSize = sizeof(float2);
			pipelineDesc.mMaxTraceRecursionDepth = 5;
			pipelineDesc.mPayloadSize = sizeof(float4);
			pipelineDesc.pGlobalRootSignature = pRootSignature[RAY_PIPELINE];
			pipelineDesc.pRayGenShader = pShaderRayGen;
			pipelineDesc.pRayGenRootSignature = nullptr;// pRayGenSignature; //nullptr to bind empty LRS
			pipelineDesc.ppMissShaders = pMissShaders;
			pipelineDesc.mMissShaderCount = 2;
			pipelineDesc.pHitGroups = hitGroups;
			pipelineDesc.mHitGroupCount = 2;
			pipelineDesc.pRaytracing = pRaytracing;
			pipelineDesc.mMaxRaysCount = mSettings.mHeight * mSettings.mWidth;
			addPipeline(pRenderer, &rtPipelineDesc, &pPipeline[RAY_PIPELINE]);

			const char* hitGroupNames[2] = { "hitGroup", "missHitGroup" };
			const char* missShaderNames[2] = { "miss", "missShadow" };

			RaytracingShaderTableDesc shaderTableDesc = {};
			shaderTableDesc.pPipeline = pPipeline[RAY_PIPELINE];
			shaderTableDesc.pRayGenShader = "rayGen";
			shaderTableDesc.mMissShaderCount = 2;
			shaderTableDesc.pMissShaders = missShaderNames;
			shaderTableDesc.mHitGroupCount = 2;
			shaderTableDesc.pHitGroups = hitGroupNames;
			addRaytracingShaderTable(pRaytracing, &shaderTableDesc, &pShaderTable);
		}

#if USE_DENOISER
		{
			RasterizerStateDesc rasterState = {};
			rasterState.mCullMode = CULL_MODE_BACK;
			rasterState.mFrontFace = FRONT_FACE_CW;

			DepthStateDesc depthStateDesc = {};
			depthStateDesc.mDepthTest = true;
			depthStateDesc.mDepthWrite = true;
			depthStateDesc.mDepthFunc = CMP_GEQUAL;

			PipelineDesc pipelineDesc = {};
			pipelineDesc.mType = PIPELINE_TYPE_GRAPHICS;

			TinyImageFormat rtFormats[] = { pDepthNormalRenderTarget[0]->mFormat, pMotionVectorRenderTarget->mFormat };

			VertexLayout vertexLayout = {};
			vertexLayout.mBindingCount = 2;
			vertexLayout.mAttribCount = 2;
			vertexLayout.mAttribs[0].mSemantic = SEMANTIC_POSITION;
			vertexLayout.mAttribs[0].mFormat = TinyImageFormat_R32G32B32_SFLOAT;
			vertexLayout.mAttribs[0].mBinding = 0;
			vertexLayout.mAttribs[0].mLocation = 0;
			vertexLayout.mAttribs[1].mSemantic = SEMANTIC_NORMAL;
			vertexLayout.mAttribs[1].mFormat = TinyImageFormat_R32G32B32_SFLOAT;
			vertexLayout.mAttribs[1].mBinding = 1;
			vertexLayout.mAttribs[1].mLocation = 1;

			GraphicsPipelineDesc& pipelineSettings = pipelineDesc.mGraphicsDesc;
			pipelineSettings.mPrimitiveTopo = PRIMITIVE_TOPO_TRI_LIST;
			pipelineSettings.pRasterizerState = &rasterState;
			pipelineSettings.mRenderTargetCount = 2;
			pipelineSettings.pColorFormats = rtFormats;
			pipelineSettings.mDepthStencilFormat = pDepthRenderTarget->mFormat;
			pipelineSettings.pDepthState = &depthStateDesc;
			pipelineSettings.mSampleCount = SAMPLE_COUNT_1;
			pipelineSettings.mSampleQuality = 0;
			pipelineSettings.pVertexLayout = &vertexLayout;
			pipelineSettings.pRootSignature = pDenoiserInputsRootSignature;
			pipelineSettings.pShaderProgram = pDenoiserInputsShader;

			addPipeline(pRenderer, &pipelineDesc, &pDenoiserInputsPipeline);
		}
#endif

		RasterizerStateDesc rasterizerStateDesc = {};
		rasterizerStateDesc.mCullMode = CULL_MODE_NONE;

		PipelineDesc graphicsPipelineDesc = {};
		graphicsPipelineDesc.mType = PIPELINE_TYPE_GRAPHICS;
		GraphicsPipelineDesc& pipelineSettings = graphicsPipelineDesc.mGraphicsDesc;
		pipelineSettings.mPrimitiveTopo = PRIMITIVE_TOPO_TRI_LIST;
		pipelineSettings.pRasterizerState = &rasterizerStateDesc;
		pipelineSettings.mRenderTargetCount = 1;
		pipelineSettings.pColorFormats = &pSwapChain->ppRenderTargets[0]->mFormat;
		pipelineSettings.mSampleCount = pSwapChain->ppRenderTargets[0]->mSampleCount;
		pipelineSettings.mSampleQuality = pSwapChain->ppRenderTargets[0]->mSampleQuality;
		pipelineSettings.pVertexLayout = NULL;
		pipelineSettings.pRootSignature = pDisplayTextureSignature;
		pipelineSettings.pShaderProgram = pDisplayTextureShader;
		addPipeline(pRenderer, &graphicsPipelineDesc, &pDisplayTexturePipeline);
	}

	void removePipelines()
	{
		removePipeline(pRenderer, pDisplayTexturePipeline);
#if USE_DENOISER
		removePipeline(pRenderer, pDenoiserInputsPipeline);
#endif

		if (pShaderTable)
		{
			removeRaytracingShaderTable(pRaytracing, pShaderTable);
			pShaderTable = NULL;
		}
		for (uint32_t t = 0; t < RAYTRACING_TECHNIQUE_COUNT; ++t)
		{
			if (!pRootSignature[t])
			{
				continue;
			}
			removePipeline(pRenderer, pPipeline[t]);
		}
	}

	void prepareDescriptorSets()
	{
		DescriptorData params[9 + UAV_RW_FALLBACK + (USE_DENOISER * (UAV_RW_FALLBACK + 1))] = {};

		params[0].pName = "indices";
		params[0].ppBuffers = &SponzaProp.pGeom->pIndexBuffer;
		params[1].pName = "positions";
		params[1].ppBuffers = &SponzaProp.pGeom->pVertexBuffers[0];
		params[2].pName = "normals";
		params[2].ppBuffers = &SponzaProp.pGeom->pVertexBuffers[1];
		params[3].pName = "uvs";
		params[3].ppBuffers = &SponzaProp.pGeom->pVertexBuffers[2];
		params[4].pName = "materialIndices";
		params[4].ppBuffers = &SponzaProp.pMaterialIdStream;
		params[5].pName = "materialTextureIndices";
		params[5].ppBuffers = &SponzaProp.pMaterialTexturesStream;
		params[6].pName = "materialTextures";
		params[6].ppTextures = pMaterialTextures;
		params[6].mCount = TOTAL_IMGS;
		params[7].pName = "gRtScene";
		params[7].ppAccelerationStructures = &pSponzaAS;
		params[8].pName = "gOutput";
		params[8].ppTextures = &pComputeOutput;
#if UAV_RW_FALLBACK || USE_DENOISER
		uint32_t paramIndex = 9;
#if UAV_RW_FALLBACK
		params[paramIndex].pName = "gInput";
		params[paramIndex].ppTextures = &pComputeOutput;
		++paramIndex;
#endif
#if USE_DENOISER
		params[paramIndex].pName = "gAlbedoOutput";
		params[paramIndex].ppTextures = &pAlbedoTexture;
		++paramIndex;
#if UAV_RW_FALLBACK
		params[paramIndex].pName = "gAlbedoInput";
		params[paramIndex].ppTextures = &pAlbedoTexture;
		++paramIndex;
#endif
#endif
#endif
		for (uint32_t t = 0; t < RAYTRACING_TECHNIQUE_COUNT; ++t)
		{
			if (!pRootSignature[t])
			{
				continue;
			}
			updateDescriptorSet(pRenderer, 0, pDescriptorSetRaytracing[t], TF_ARRAY_COUNT(params), params);

			for (uint32_t i = 0; i < gDataBufferCount; ++i)
			{
				DescriptorData params[1] = {};
				params[0].pName = "gSettings";
				params[0].ppBuffers = &pRayGenConfigBuffer[i];
				updateDescriptorSet(pRenderer, i, pDescriptorSetUniforms[t], 1, params);
			}
		}

		for (uint32_t i = 0; i < gDataBufferCount; ++i)
		{
			params[0].pName = "uTex0";
			params[0].ppTextures = &pComputeOutput;
#if USE_DENOISER
			params[1].pName = "albedoTex";
			params[1].ppTextures = &pAlbedoTexture;
#endif
			updateDescriptorSet(pRenderer, i, pDescriptorSetTexture, 1 + USE_DENOISER, params);
		}

#if USE_DENOISER
		params[0].pName = "gSettings";
		for (uint32_t i = 0; i < gDataBufferCount; ++i)
		{
			params[0].ppBuffers = &pRayGenConfigBuffer[i];
			updateDescriptorSet(pRenderer, i, pDenoiserInputsDescriptorSet, 1, params);
		}
#endif
	}

	const char* GetName()
	{
		return "16_Raytracing";
	}

	/************************************************************************/
	// Data
	/************************************************************************/
private:
	// Two sets of resources (one in flight and one being used on CPU)
	static const uint32_t gDataBufferCount = 2;

	Renderer*               pRenderer = NULL;
	Raytracing*	            pRaytracing = NULL;
	Queue*                  pQueue = NULL;
	GpuCmdRing              mCmdRing = {};
	Buffer*                 pRayGenConfigBuffer[gDataBufferCount] = {};
	AccelerationStructure*  pSponzaBottomAS = NULL;
	AccelerationStructure*  pSponzaAS = NULL;
	Shader*	                pShaderRayQuery = NULL;

	Shader*	                pShaderRayGen = NULL;
	Shader*	                pShaderClosestHit = NULL;
	Shader*	                pShaderMiss = NULL;
	Shader*	                pShaderMissShadow = NULL;

    Shader*                 pDisplayTextureShader = NULL;
    Sampler*                pSampler = NULL;
	Sampler*                pLinearSampler = NULL;
	RootSignature*          pRootSignature[RAYTRACING_TECHNIQUE_COUNT] = {};
    RootSignature*          pDisplayTextureSignature = NULL;
	DescriptorSet*          pDescriptorSetRaytracing[RAYTRACING_TECHNIQUE_COUNT] = {};
	DescriptorSet*          pDescriptorSetUniforms[RAYTRACING_TECHNIQUE_COUNT] = {};
	DescriptorSet*          pDescriptorSetTexture = NULL;
	Pipeline*               pPipeline[RAYTRACING_TECHNIQUE_COUNT] = {};
    Pipeline*               pDisplayTexturePipeline = NULL;
	RaytracingShaderTable*  pShaderTable = NULL;
	SwapChain*              pSwapChain = NULL;
	Texture*                pComputeOutput = NULL;
	Semaphore*              pImageAcquiredSemaphore = NULL;
	uint32_t                mFrameIdx = 0;
	PathTracingData         mPathTracingData = {};
	UIComponent*            pGuiWindow = NULL;
	DynamicUIWidgets        mDynamicWidgets[2] = {};
	float3                  mLightDirection = float3(0.2f, 1.8f, 0.1f);

#if USE_DENOISER
	Texture*                pAlbedoTexture = NULL;
	DescriptorSet*          pDenoiserInputsDescriptorSet = NULL;
	RenderTarget*           pDepthNormalRenderTarget[2] = {};
	RenderTarget*           pMotionVectorRenderTarget = NULL;
	RenderTarget*           pDepthRenderTarget = NULL;
	RootSignature*          pDenoiserInputsRootSignature = NULL;
	Shader*                 pDenoiserInputsShader = NULL;
	Pipeline*               pDenoiserInputsPipeline = NULL;
	SSVGFDenoiser*          pDenoiser = NULL;
#endif
};

DEFINE_APPLICATION_MAIN(UnitTest_NativeRaytracing)
