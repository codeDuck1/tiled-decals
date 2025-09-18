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
        DECL_BUFFER(Persistent, ByteBuffer, gParticleSetsBuffer)
        DECL_BUFFER(Persistent, Buffer(PackedParticleTransparencyNode), gTransparencyList)
        DECL_SAMPLER(Persistent, SamplerState, gTextureSampler)
        DECL_SAMPLER(Persistent, SamplerState, gDepthSampler)
        DECL_SAMPLER(Persistent, SamplerState, gVBTextureFilter)
        DECL_SAMPLER(Persistent, SamplerState, gBilinearClampMiplessSampler)
#if (SAMPLE_COUNT > 1)
        DECL_TEXTURE(Persistent, Tex2DMS(float4, SAMPLE_COUNT), gVBTex)
#else
        DECL_TEXTURE(Persistent, Tex2D(float4), gVBTex)
#endif
        DECL_TEXTURE(Persistent, Tex2D(float), gDepthBuffer)
        DECL_TEXTURE(Persistent, Tex2D(float), gRainTopDownMap)
        DECL_TEXTURE(Persistent, Tex2D(float4), gShadedScene)
        DECL_TEXTURE(Persistent, Tex2D(float2), gDownsampledDepthBuffer)
        DECL_TEXTURE(Persistent, Tex2D(float), gShadowMap)
        DECL_TEXTURE(Persistent, Tex2D(float4), gInputTexture)
        DECL_TEXTURE(Persistent, Tex2D(float4), gBlitInput)
        DECL_TEXTURE(Persistent, Tex2D(float), gShadowCollector)
        /*
            The following 2 resources are needed in the OIT resolve compute path when running the UT as a Remote Server.
            Custom video encoders need the final image as input. We cannot use swapchain images for that since they can't be sampled, 
            so we need an intermediate RT, which we then blit to the swapchain. OIT cannot be blended on top of the shaded VB RT, due to how the algorithm works.
            We therefore use a compute path to save memory, without introducing any measurable overhead (tested on Pixel 7, S22).
        */
        DECL_RWTEXTURE(Persistent, RWTex2D(float), gShadowCollectorRW)
        DECL_RWTEXTURE(Persistent, RWTex2D(float4), gOITResolveOutput)
        DECL_TEXTURE(Persistent, Tex2D(float4), gPerlinNoise)
        DECL_RWTEXTURE(Persistent, RWTex3D(float4), gCurlNoiseRW)
        DECL_TEXTURE(Persistent, Tex3D(float4), gCurlNoise)
        DECL_BUFFER(Persistent, Buffer(LightData), gPointLightBuffer);
        DECL_ARRAY_TEXTURES(Persistent, Tex2D(float), gIESTextures, MAX_IES_PROFILES)
        // Array of textures for each particle set
        DECL_ARRAY_TEXTURES(Persistent, Tex2D(float4), ParticleTextures, MAX_PARTICLE_TEXTURES_COUNT)
        DECL_ARRAY_TEXTURES(Persistent, Tex2DArray(float4), gAtlasTextures, MAX_ATLAS_COUNT)
        DECL_ARRAY_TEXTURES(Persistent, Tex2D(float4), gAllTextures, MAX_TEXTURE_UNITS)
    END_SRT_SET(Persistent)
