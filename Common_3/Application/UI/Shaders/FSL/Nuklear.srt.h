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

#ifndef NUKLEAR_SRT_H
#define NUKLEAR_SRT_H

BEGIN_SRT(NkSrtData)
	BEGIN_SRT_SET(PerBatch)
		DECL_TEXTURE(PerBatch, Tex2D(float4), gUITexture)
		DECL_CBUFFER(PerBatch, CBUFFER(UniformBlock), gUniformBlock)
    END_SRT_SET(PerBatch)
	BEGIN_SRT_SET(PerDraw)
#if SAMPLE_COUNT == 1
		DECL_TEXTURE(PerDraw, Tex2D(float4), gTexture)
#else
		DECL_TEXTURE(PerDraw, Tex2DMS(float4, SAMPLE_COUNT), gTexture)
#endif
    END_SRT_SET(PerDraw)
END_SRT(NkSrtData)


#endif
