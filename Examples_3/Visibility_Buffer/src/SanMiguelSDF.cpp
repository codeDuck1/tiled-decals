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

#include "../../../Common_3/Resources/ResourceLoader/Interfaces/IResourceLoader.h"

#include "SanMiguelSDF.h"

#include "../../../Common_3/Utilities/Interfaces/IFileSystem.h"
#include "../../../Common_3/Utilities/Interfaces/ILog.h"

#include "../../../Common_3/Utilities/Interfaces/IMemory.h"

void loadBakedSDFData(SDFMesh* outMesh, uint32_t startIdx, bool generateSDFVolumeData, SDFVolumeData** sdfVolumeInstances,
                      GenerateVolumeDataFromFileFunc generateVolumeDataFromFileFunc)
{
    UNREF_PARAM(generateSDFVolumeData);
    uint32_t idxFirstMeshInGroup = 0;

    // for each submesh group.
    // in case there is no submesh groups, numSubMeshesGroups = numSubMeshes in the geometry
    for (uint32_t groupNum = 0; groupNum < outMesh->numSubMeshesGroups; ++groupNum)
    {
        MeshInfo&      meshInfo = outMesh->pSubMeshesInfo[idxFirstMeshInGroup];
        uint32_t       meshGroupSize = outMesh->pSubMeshesGroupsSizes ? outMesh->pSubMeshesGroupsSizes[groupNum] : 1;
        SDFVolumeData* volumeData = NULL;

        (*generateVolumeDataFromFileFunc)(&volumeData, &meshInfo);

        sdfVolumeInstances[startIdx++] = volumeData;

        if (volumeData)
        {
            meshInfo.sdfGenerated = true;
            ++outMesh->numGeneratedSDFMeshes;
        }

        idxFirstMeshInGroup += meshGroupSize;
    }
}

void adjustAABB(AABB* ownerAABB, const vec3& point)
{
    ownerAABB->min.x = (fminf(point.x, ownerAABB->min.x));
    ownerAABB->min.y = (fminf(point.y, ownerAABB->min.y));
    ownerAABB->min.z = (fminf(point.z, ownerAABB->min.z));

    ownerAABB->max.x = (fmaxf(point.x, ownerAABB->max.x));
    ownerAABB->max.y = (fmaxf(point.y, ownerAABB->max.y));
    ownerAABB->max.z = (fmaxf(point.z, ownerAABB->max.z));
}
void adjustAABB(AABB* ownerAABB, const AABB& otherAABB)
{
    ownerAABB->min.x = (fminf(otherAABB.min.x, ownerAABB->min.x));
    ownerAABB->min.y = (fminf(otherAABB.min.y, ownerAABB->min.y));
    ownerAABB->min.z = (fminf(otherAABB.min.z, ownerAABB->min.z));

    ownerAABB->max.x = (fmaxf(otherAABB.max.x, ownerAABB->max.x));
    ownerAABB->max.y = (fmaxf(otherAABB.max.y, ownerAABB->max.y));
    ownerAABB->max.z = (fmaxf(otherAABB.max.z, ownerAABB->max.z));
}

void alignAABB(AABB* ownerAABB, float alignment)
{
    vec3 boxMin = ownerAABB->min / alignment;
    boxMin = vec3(floorf(boxMin.x) * alignment, floorf(boxMin.y) * alignment, 0.0f);
    vec3 boxMax = ownerAABB->max / alignment;
    boxMax = vec3(ceilf(boxMax.x) * alignment, ceilf(boxMax.y) * alignment, 0.0f);
    *ownerAABB = AABB(boxMin, boxMax);
}

vec3 calculateAABBSize(const AABB* ownerAABB) { return ownerAABB->max - ownerAABB->min; }

vec3 calculateAABBExtent(const AABB* ownerAABB) { return 0.5f * (ownerAABB->max - ownerAABB->min); }

vec3 calculateAABBCenter(const AABB* ownerAABB) { return (ownerAABB->max + ownerAABB->min) * 0.5f; }
