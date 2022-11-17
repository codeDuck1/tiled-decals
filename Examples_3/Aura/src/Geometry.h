/*
 * Copyright (c) 2017-2022 The Forge Interactive Inc.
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

#ifndef Geometry_h
#define Geometry_h

#include "../../../Common_3/Utilities/ThirdParty/OpenSource/EASTL/vector.h"
#include "../../../Common_3/Graphics/Interfaces/IGraphics.h"
#include "../../../Common_3/Resources/ResourceLoader/Interfaces/IResourceLoader.h"

#define NO_FSL_DEFINITIONS
#include "Shaders/FSL/shader_defs.h.fsl"

#define MAX_PATH 260

// Type definitions

typedef struct SceneVertexPos
{
	float x, y, z;
} SceneVertexPos;


typedef struct Material
{
	bool twoSided;
	bool alphaTested;
} Material;

typedef struct Scene
{
	Geometry*                          geom;
	Material*                          materials;
	char**                             textures;
	char**                             normalMaps;
	char**                             specularMaps;
} Scene;

// Exposed functions

Scene* loadScene(const char* pFileName, float scale, float offsetX, float offsetY, float offsetZ);
void   removeScene(Scene* scene);

void createCubeBuffers(Renderer* pRenderer, CmdPool* cmdPool, Buffer** outVertexBuffer, Buffer** outIndexBuffer);

#endif
