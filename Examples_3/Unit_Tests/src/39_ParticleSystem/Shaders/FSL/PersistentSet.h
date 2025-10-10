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

	BEGIN_SRT_SET(Persistent)
        DECL_BUFFER(Persistent, ByteBuffer, gVertexPositionBuffer)
        DECL_BUFFER(Persistent, ByteBuffer, gVertexTexCoordBuffer)
        DECL_BUFFER(Persistent, ByteBuffer, gVertexNormalBuffer)
        DECL_BUFFER(Persistent, ByteBuffer, gIndexDataBuffer)
        DECL_BUFFER(Persistent, Buffer(uint), gLightClustersCount)
        DECL_BUFFER(Persistent, Buffer(uint), gLightClusters)
        DECL_BUFFER(Persistent, Buffer(uint), gBitfieldBuffer)
        DECL_BUFFER(Persistent, Buffer(uint), gTransparencyListHeads)
        DECL_BUFFER(Persistent, Buffer(MeshConstants), gMeshConstantsBuffer)
        DECL_BUFFER(Persistent, Buffer(AtlasPlacement), gAtlasPlacementsBuffer)
        DECL_BUFFER(Persistent, ByteBuffer, gParticlesDataBuffer)
        DECL_BUFFER(Persistent, Buffer(ParticleSet), gParticleSetsBuffer)
        DECL_BUFFER(Persistent, Buffer(PackedParticleTransparencyNode), gTransparencyList)
        DECL_BUFFER(Persistent, Buffer(LightData), gPointLightBuffer)
        DECL_SAMPLER(Persistent, SamplerState, gGradientsSampler)
        DECL_SAMPLER(Persistent, SamplerState, gTextureSampler)
        DECL_SAMPLER(Persistent, SamplerState, gBilinearClampSampler)
        DECL_SAMPLER(Persistent, SamplerState, gPointClampSampler)
        DECL_SAMPLER(Persistent, SamplerState, gBilinearClampMiplessSampler)
        DECL_SAMPLER(Persistent, SamplerState, gBilinearRepeatSampler)
#if (SAMPLE_COUNT > 1)
        DECL_TEXTURE(Persistent, Tex2DMS(float4, SAMPLE_COUNT), gVBTex)
#else
        DECL_TEXTURE(Persistent, Tex2D(float4), gVBTex)
#endif
        DECL_TEXTURE(Persistent, Tex2D(float4), gGradientsTexture)
        DECL_TEXTURE(Persistent, Tex2D(float4), gInputTexture)
        DECL_TEXTURE(Persistent, Tex2D(float4), gBlitInput)
        DECL_TEXTURE(Persistent, Tex2D(float4), gShadedScene)
        DECL_TEXTURE(Persistent, Tex2D(float4), gPerlinNoise)
        DECL_TEXTURE(Persistent, Tex2D(float2), gBlueNoise)
        DECL_TEXTURE(Persistent, Tex2D(float2), gDownsampledDepthBuffer)
        DECL_TEXTURE(Persistent, Tex2D(float), gDepthBuffer)
        DECL_TEXTURE(Persistent, Tex2D(float), gShadowMap)
        DECL_TEXTURE(Persistent, Tex2D(float), gShadowCollector)
        DECL_TEXTURE(Persistent, TexCubeArray(float), gDepthCube)
        DECL_TEXTURE(Persistent, Tex2D(uint2), gRTGIResult)
        DECL_TEXTURE(Persistent, Tex2D(float), gRainTopDownMap)
        DECL_TEXTURE(Persistent, Tex3D(float4), gCurlNoise)
        DECL_TEXTURE(Persistent, Tex2D(float2), gBRDFIntegrationMap)
        DECL_TEXTURE(Persistent, TexCube(float4), gIrradianceMap)
        DECL_TEXTURE(Persistent, TexCube(float4), gSpecularMap)
        DECL_TEXTURE(Persistent, TexCube(float4), gCubemapColor)
        DECL_TEXTURE(Persistent, TexCube(float), gCubemapDepth)
        DECL_TEXTURE(Persistent, TexCube(float2), gCubemapNormal)
        DECL_TEXTURE(Persistent, TexCube(float3), gShadedCubemap)
        DECL_WTEXTURE(Persistent, WTex2DArray(float3), gShadedCubemapRW)

        DECL_ARRAY_TEXTURES(Persistent, Tex3D(float4), gProbeVolumesL0Read, CASCADE_COUNT)
        DECL_ARRAY_TEXTURES(Persistent, Tex3D(float4), gProbeVolumesL1Read, CASCADE_L1_TEXTURES_COUNT)
	
        DECL_ARRAY_TEXTURES(Persistent, Tex2D(float), gIESTextures, MAX_IES_PROFILES)
        // Array of textures for each particle set
        DECL_ARRAY_TEXTURES(Persistent, Tex2D(float4), ParticleTextures, MAX_PARTICLE_TEXTURES_COUNT)
        DECL_ARRAY_TEXTURES(Persistent, Tex2DArray(float4), gAtlasTextures, MAX_ATLAS_COUNT)
        DECL_ARRAY_TEXTURES(Persistent, Tex2D(float4), gAllTextures, MAX_TEXTURE_UNITS)
        // Volumetric
        DECL_TEXTURE(Persistent, Tex3D(float4), gVolumetricFogTexture)
    END_SRT_SET(Persistent)
