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

#pragma once

typedef uint16_t TextureID;
typedef uint64_t TextureBundleID;
typedef struct TextureMetadataBlob
{
    size_t           mTextureCount;
    char*            pTextureNames;
    size_t           mMeshCount;
    TextureBundleID* pTextureBundleIDs;
} TextureMetadataBlob;

typedef struct GeoMetadataBlob
{
    size_t mGeoCount;
    size_t mNameBufferSize;
    char*  pGeoNames;
} GeoMetadataBlob;

#define MAX_TEXTURE_BUNDLES          0xFFFF
#define GET_COLOR_TEXID(bundleID)    (TextureID)(bundleID & 0xFFFF)
#define GET_SPEC_TEXID(bundleID)     (TextureID)((bundleID >> 16) & 0xFFFF)
#define GET_NORMAL_TEXID(bundleID)   (TextureID)((bundleID >> 32) & 0xFFFF)
#define GET_MATERIAL_FLAGS(bundleID) (TextureID)((bundleID >> 48) & 0xFFFF)

typedef uint16_t MaterialFlags;
enum MaterialFlagBits
{
    MATERIAL_FLAG_NONE = 0,
    MATERIAL_FLAG_TWO_SIDED = (1 << 0),
    MATERIAL_FLAG_ALPHA_TESTED = (1 << 1),
    MATERIAL_FLAG_TRANSPARENT = (1 << 2),
    MATERIAL_FLAG_DOUBLE_VOXEL_SIZE = (1 << 3),
    MATERIAL_FLAG_ALL = MATERIAL_FLAG_TWO_SIDED | MATERIAL_FLAG_ALPHA_TESTED | MATERIAL_FLAG_DOUBLE_VOXEL_SIZE
};

static inline TextureBundleID PackTextureBundle(TextureID baseTexIndex, TextureID specTexIndex, TextureID normTexIndex,
                                                MaterialFlags matFlags)
{
    return ((TextureBundleID)baseTexIndex | ((TextureBundleID)specTexIndex << 16) | ((TextureBundleID)normTexIndex << 32) |
            ((TextureBundleID)matFlags << 48));
}