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
 * "License"); you may not use this file except compliance
 * with the License.  You may obtaa copy of the License at
 *
 *   http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to writing,
 * software distributed under the License is distributed on an
 * "AS IS" BASIS, WITHOUT WARRANTIES OR CONDITIONS OF ANY
 * KIND, either express or implied.  See the License for the
 * specific language governing permissions and limitations
 * under the License.
 */

#ifndef _MATH_FSL_H
#define _MATH_FSL_H

#ifdef ISPC

#define TARGET_MATRIX_ROW_MAJOR  0
#define ALLOW_FUNCTION_OVERLOAD  1

#elif defined(DIRECT3D11) || defined(DIRECT3D12)

#define TARGET_MATRIX_ROW_MAJOR 1
#define ALLOW_FUNCTION_OVERLOAD 1

#elif defined(VULKAN)

#define TARGET_MATRIX_ROW_MAJOR 0
#define ALLOW_FUNCTION_OVERLOAD 1

#elif defined(METAL)

#define TARGET_MATRIX_ROW_MAJOR 0
#define ALLOW_FUNCTION_OVERLOAD 1

#elif defined(ORBIS)

#define TARGET_MATRIX_ROW_MAJOR 0
#define ALLOW_FUNCTION_OVERLOAD 1

#elif defined(PROSPERO)

#define TARGET_MATRIX_ROW_MAJOR 0
#define ALLOW_FUNCTION_OVERLOAD 1

#elif defined(__cplusplus)

#define TARGET_MATRIX_ROW_MAJOR 0
#define ALLOW_FUNCTION_OVERLOAD 1

#elif defined(__STDC_VERSION__)

#define TARGET_MATRIX_ROW_MAJOR 0
#define ALLOW_FUNCTION_OVERLOAD 0

#else
#error Unhandled Fsl Target (or the target macro is not defined)
#endif

#if TARGET_MATRIX_ROW_MAJOR

////////////////
// Row–major matrix access

inline void   f4x4SetElem(inout f4x4 M, int i, int j, float val) { M[j][i] = val; }
inline float  f4x4GetElem(f4x4 M, int i, int j) { return M[j][i]; }
inline float4 f4x4GetCol(f4x4 M, const uint i)
{
    float4 ret;
    ret.x = M[0][i];
    ret.y = M[1][i];
    ret.z = M[2][i];
    ret.w = M[3][i];
    return ret;
}
inline f4x4 f4x4SetCol(inout f4x4 M, float4 col, const uint i)
{
    M[0][i] = col[0];
    M[1][i] = col[1];
    M[2][i] = col[2];
    M[3][i] = col[3];
    return M;
}
inline float4 f4x4GetRow(f4x4 M, const uint i) { return M[i]; }
inline f4x4   f4x4SetRow(inout f4x4 M, float4 row, const uint i)
{
    M[i] = row;
    return M;
}

inline float3 f4x3GetCol(f4x3 M, const uint i)
{
    float3 ret;
    ret.x = M[0][i];
    ret.y = M[1][i];
    ret.z = M[2][i];
    return ret;
}
inline f4x3 f4x3SetCol(inout f4x3 M, float3 col, const uint i)
{
    M[0][i] = col[0];
    M[1][i] = col[1];
    M[2][i] = col[2];
    return M;
}
inline float4 f4x3GetRow(f4x3 M, const uint i) { return M[i]; }
inline f4x3   f4x3SetRow(inout f4x3 M, float4 row, const uint i)
{
    M[i] = row;
    return M;
}

inline float2 f4x2GetCol(f4x2 M, const uint i)
{
    float2 ret;
    ret.x = M[0][i];
    ret.y = M[1][i];
    return ret;
}
inline f4x2 f4x2SetCol(inout f4x2 M, float2 col, const uint i)
{
    M[0][i] = col[0];
    M[1][i] = col[1];
    return M;
}
inline float4 f4x2GetRow(f4x2 M, const uint i) { return M[i]; }
inline f4x2   f4x2SetRow(inout f4x2 M, float4 row, const uint i)
{
    M[i] = row;
    return M;
}

inline float4 f3x4GetCol(f3x4 M, const uint i)
{
    float4 ret;
    ret.x = M[0][i];
    ret.y = M[1][i];
    ret.z = M[2][i];
    ret.w = M[3][i];
    return ret;
}
inline f3x4 f3x4SetCol(inout f3x4 M, float4 col, const uint i)
{
    M[0][i] = col[0];
    M[1][i] = col[1];
    M[2][i] = col[2];
    M[3][i] = col[3];
    return M;
}
inline float3 f3x4GetRow(f3x4 M, const uint i) { return M[i]; }
inline f3x4   f3x4SetRow(inout f3x4 M, float3 row, const uint i)
{
    M[i] = row;
    return M;
}

inline float3 f3x3GetCol(f3x3 M, const uint i)
{
    float3 ret;
    ret.x = M[0][i];
    ret.y = M[1][i];
    ret.z = M[2][i];
    return ret;
}
inline f3x3 f3x3SetCol(inout f3x3 M, float3 col, const uint i)
{
    M[0][i] = col[0];
    M[1][i] = col[1];
    M[2][i] = col[2];
    return M;
}
inline float3 f3x3GetRow(f3x3 M, const uint i) { return M[i]; }
inline f3x3   f3x3SetRow(inout f3x3 M, float3 row, const uint i)
{
    M[i] = row;
    return M;
}

inline float2 f3x2GetCol(f3x2 M, const uint i)
{
    float2 ret;
    ret.x = M[0][i];
    ret.y = M[1][i];
    return ret;
}
inline f3x2 f3x2SetCol(inout f3x2 M, float2 col, const uint i)
{
    M[0][i] = col[0];
    M[1][i] = col[1];
    return M;
}
inline float3 f3x2GetRow(f3x2 M, const uint i) { return M[i]; }
inline f3x2   f3x2SetRow(inout f3x2 M, float3 row, const uint i)
{
    M[i] = row;
    return M;
}

inline float4 f2x4GetCol(f2x4 M, const uint i)
{
    float4 ret;
    ret.x = M[0][i];
    ret.y = M[1][i];
    ret.z = M[2][i];
    ret.w = M[3][i];
    return ret;
}
inline f2x4 f2x4SetCol(inout f2x4 M, float4 col, const uint i)
{
    M[0][i] = col[0];
    M[1][i] = col[1];
    M[2][i] = col[2];
    M[3][i] = col[3];
    return M;
}
inline float2 f2x4GetRow(f2x4 M, const uint i) { return M[i]; }
inline f2x4   f2x4SetRow(inout f2x4 M, float2 row, const uint i)
{
    M[i] = row;
    return M;
}

inline float3 f2x3GetCol(f2x3 M, const uint i)
{
    float3 ret;
    ret.x = M[0][i];
    ret.y = M[1][i];
    ret.z = M[2][i];
    return ret;
}
inline f2x3 f2x3SetCol(inout f2x3 M, float3 col, const uint i)
{
    M[0][i] = col[0];
    M[1][i] = col[1];
    M[2][i] = col[2];
    return M;
}
inline float2 f2x3GetRow(f2x3 M, const uint i) { return M[i]; }
inline f2x3   f2x3SetRow(inout f2x3 M, float2 row, const uint i)
{
    M[i] = row;
    return M;
}

inline float2 f2x2GetCol(f2x2 M, const uint i)
{
    float2 ret;
    ret.x = M[0][i];
    ret.y = M[1][i];
    return ret;
}
inline f2x2 f2x2SetCol(inout f2x2 M, float2 col, const uint i)
{
    M[0][i] = col[0];
    M[1][i] = col[1];
    return M;
}
inline float2 f2x2GetRow(f2x2 M, const uint i) { return M[i]; }
inline f2x2   f2x2SetRow(inout f2x2 M, float2 row, const uint i)
{
    M[i] = row;
    return M;
}

#else

////////////////
// Column–major matrix access

inline void   f4x4SetElem(inout f4x4 M, int i, int j, float val) { M[i][j] = val; }
inline float  f4x4GetElem(f4x4 M, int i, int j) { return M[i][j]; }
inline float4 f4x4GetCol(f4x4 M, const uint i) { return M[i]; }
inline f4x4   f4x4SetCol(inout f4x4 M, float4 col, const uint i)
{
    M[i] = col;
    return M;
}
inline float4 f4x4GetRow(f4x4 M, const uint i)
{
    float4 ret;
    ret.x = M[0][i];
    ret.y = M[1][i];
    ret.z = M[2][i];
    ret.w = M[3][i];
    return ret;
}
inline f4x4 f4x4SetRow(inout f4x4 M, float4 row, const uint i)
{
    M[0][i] = row.x;
    M[1][i] = row.y;
    M[2][i] = row.z;
    M[3][i] = row.w;
    return M;
}

inline float3 f4x3GetCol(f4x3 M, const uint i) { return M[i]; }
inline f4x3   f4x3SetCol(inout f4x3 M, float3 col, const uint i)
{
    M[i] = col;
    return M;
}
inline float4 f4x3GetRow(f4x3 M, const uint i)
{
    float4 ret;
    ret.x = M[0][i];
    ret.y = M[1][i];
    ret.z = M[2][i];
    ret.w = M[3][i];
    return ret;
}
inline f4x3 f4x3SetRow(inout f4x3 M, float4 row, const uint i)
{
    M[0][i] = row.x;
    M[1][i] = row.y;
    M[2][i] = row.z;
    M[3][i] = row.w;
    return M;
}

inline float2 f4x2GetCol(f4x2 M, const uint i) { return M[i]; }
inline f4x2   f4x2SetCol(inout f4x2 M, float2 col, const uint i)
{
    M[i] = col;
    return M;
}
inline float4 f4x2GetRow(f4x2 M, const uint i)
{
    float4 ret;
    ret.x = M[0][i];
    ret.y = M[1][i];
    ret.z = M[2][i];
    ret.w = M[3][i];
    return ret;
}
inline f4x2 f4x2SetRow(inout f4x2 M, float4 row, const uint i)
{
    M[0][i] = row.x;
    M[1][i] = row.y;
    M[2][i] = row.z;
    M[3][i] = row.w;
    return M;
}

inline float4 f3x4GetCol(f3x4 M, const uint i) { return M[i]; }
inline f3x4   f3x4SetCol(inout f3x4 M, float4 col, const uint i)
{
    M[i] = col;
    return M;
}
inline float3 f3x4GetRow(f3x4 M, const uint i)
{
    float3 ret;
    ret.x = M[0][i];
    ret.y = M[1][i];
    ret.z = M[2][i];
    return ret;
}
inline f3x4 f3x4SetRow(inout f3x4 M, float3 row, const uint i)
{
    M[0][i] = row.x;
    M[1][i] = row.y;
    M[2][i] = row.z;
    return M;
}

inline float3 f3x3GetCol(f3x3 M, const uint i) { return M[i]; }
inline f3x3   f3x3SetCol(inout f3x3 M, float3 col, const uint i)
{
    M[i] = col;
    return M;
}
inline float3 f3x3GetRow(f3x3 M, const uint i)
{
    float3 ret;
    ret.x = M[0][i];
    ret.y = M[1][i];
    ret.z = M[2][i];
    return ret;
}
inline f3x3 f3x3SetRow(inout f3x3 M, float3 row, const uint i)
{
    M[0][i] = row.x;
    M[1][i] = row.y;
    M[2][i] = row.z;
    return M;
}

inline float2 f3x2GetCol(f3x2 M, const uint i) { return M[i]; }
inline f3x2   f3x2SetCol(inout f3x2 M, float2 col, const uint i)
{
    M[i] = col;
    return M;
}
inline float3 f3x2GetRow(f3x2 M, const uint i)
{
    float3 ret;
    ret.x = M[0][i];
    ret.y = M[1][i];
    ret.z = M[2][i];
    return ret;
}
inline f3x2 f3x2SetRow(inout f3x2 M, float3 row, const uint i)
{
    M[0][i] = row.x;
    M[1][i] = row.y;
    M[2][i] = row.z;
    return M;
}

inline float4 f2x4GetCol(f2x4 M, const uint i) { return M[i]; }
inline f2x4   f2x4SetCol(inout f2x4 M, float4 col, const uint i)
{
    M[i] = col;
    return M;
}
inline float2 f2x4GetRow(f2x4 M, const uint i)
{
    float2 ret;
    ret.x = M[0][i];
    ret.y = M[1][i];
    return ret;
}
inline f2x4 f2x4SetRow(inout f2x4 M, float2 row, const uint i)
{
    M[0][i] = row.x;
    M[1][i] = row.y;
    return M;
}

inline float3 f2x3GetCol(f2x3 M, const uint i) { return M[i]; }
inline f2x3   f2x3SetCol(inout f2x3 M, float3 col, const uint i)
{
    M[i] = col;
    return M;
}
inline float2 f2x3GetRow(f2x3 M, const uint i)
{
    float2 ret;
    ret.x = M[0][i];
    ret.y = M[1][i];
    return ret;
}
inline f2x3 f2x3SetRow(inout f2x3 M, float2 row, const uint i)
{
    M[0][i] = row.x;
    M[1][i] = row.y;
    return M;
}

inline float2 f2x2GetCol(f2x2 M, const uint i) { return M[i]; }
inline f2x2   f2x2SetCol(inout f2x2 M, float2 col, const uint i)
{
    M[i] = col;
    return M;
}
inline float2 f2x2GetRow(f2x2 M, const uint i)
{
    float2 ret;
    ret.x = M[0][i];
    ret.y = M[1][i];
    return ret;
}
inline f2x2 f2x2SetRow(inout f2x2 M, float2 row, const uint i)
{
    M[0][i] = row.x;
    M[1][i] = row.y;
    return M;
}
#endif

#ifdef ALLOW_FUNCTION_OVERLOAD

inline void   setElem(inout f4x4 M, int i, int j, float val) { f4x4SetElem(M, i, j, val); }
inline float  getElem(f4x4 M, int i, int j) { return f4x4GetElem(M, i, j); }
inline float4 getCol(f4x4 M, const uint i) { return f4x4GetCol(M, i); }
inline f4x4   setCol(inout f4x4 M, float4 col, const uint i) { return f4x4SetCol(M, col, i); }
inline float4 getRow(f4x4 M, const uint i) { return f4x4GetRow(M, i); }
inline f4x4   setRow(inout f4x4 M, float4 row, const uint i) { return f4x4SetRow(M, row, i); }

inline float3 getCol(f4x3 M, const uint i) { return f4x3GetCol(M, i); }
inline f4x3   setCol(inout f4x3 M, float3 col, const uint i) { return f4x3SetCol(M, col, i); }
inline float4 getRow(f4x3 M, const uint i) { return f4x3GetRow(M, i); }
inline f4x3   setRow(inout f4x3 M, float4 row, const uint i) { return f4x3SetRow(M, row, i); }

inline float2 getCol(f4x2 M, const uint i) { return f4x2GetCol(M, i); }
inline f4x2   setCol(inout f4x2 M, float2 col, const uint i) { return f4x2SetCol(M, col, i); }
inline float4 getRow(f4x2 M, const uint i) { return f4x2GetRow(M, i); }
inline f4x2   setRow(inout f4x2 M, float4 row, const uint i) { return f4x2SetRow(M, row, i); }

inline float4 getCol(f3x4 M, const uint i) { return f3x4GetCol(M, i); }
inline f3x4   setCol(inout f3x4 M, float4 col, const uint i) { return f3x4SetCol(M, col, i); }
inline float3 getRow(f3x4 M, const uint i) { return f3x4GetRow(M, i); }
inline f3x4   setRow(inout f3x4 M, float3 row, const uint i) { return f3x4SetRow(M, row, i); }

inline float3 getCol(f3x3 M, const uint i) { return f3x3GetCol(M, i); }
inline f3x3   setCol(inout f3x3 M, float3 col, const uint i) { return f3x3SetCol(M, col, i); }
inline float3 getRow(f3x3 M, const uint i) { return f3x3GetRow(M, i); }
inline f3x3   setRow(inout f3x3 M, float3 row, const uint i) { return f3x3SetRow(M, row, i); }

inline float2 getCol(f3x2 M, const uint i) { return f3x2GetCol(M, i); }
inline f3x2   setCol(inout f3x2 M, float2 col, const uint i) { return f3x2SetCol(M, col, i); }
inline float3 getRow(f3x2 M, const uint i) { return f3x2GetRow(M, i); }
inline f3x2   setRow(inout f3x2 M, float3 row, const uint i) { return f3x2SetRow(M, row, i); }

inline float4 getCol(f2x4 M, const uint i) { return f2x4GetCol(M, i); }
inline f2x4   setCol(inout f2x4 M, float4 col, const uint i) { return f2x4SetCol(M, col, i); }
inline float2 getRow(f2x4 M, const uint i) { return f2x4GetRow(M, i); }
inline f2x4   setRow(inout f2x4 M, float2 row, const uint i) { return f2x4SetRow(M, row, i); }

inline float3 getCol(f2x3 M, const uint i) { return f2x3GetCol(M, i); }
inline f2x3   setCol(inout f2x3 M, float3 col, const uint i) { return f2x3SetCol(M, col, i); }
inline float2 getRow(f2x3 M, const uint i) { return f2x3GetRow(M, i); }
inline f2x3   setRow(inout f2x3 M, float2 row, const uint i) { return f2x3SetRow(M, row, i); }

inline float2 getCol(f2x2 M, const uint i) { return f2x2GetCol(M, i); }
inline f2x2   setCol(inout f2x2 M, float2 col, const uint i) { return f2x2SetCol(M, col, i); }
inline float2 getRow(f2x2 M, const uint i) { return f2x2GetRow(M, i); }
inline f2x2   setRow(inout f2x2 M, float2 row, const uint i) { return f2x2SetRow(M, row, i); }

#define getCol0(M)    getCol(M, 0)
#define getCol1(M)    getCol(M, 1)
#define getCol2(M)    getCol(M, 2)
#define getCol3(M)    getCol(M, 3)

#define getRow0(M)    getRow(M, 0)
#define getRow1(M)    getRow(M, 1)
#define getRow2(M)    getRow(M, 2)
#define getRow3(M)    getRow(M, 3)

#define setCol0(M, C) setCol(M, C, 0)
#define setCol1(M, C) setCol(M, C, 1)
#define setCol2(M, C) setCol(M, C, 2)
#define setCol3(M, C) setCol(M, C, 3)

#define setRow0(M, R) setRow(M, R, 0)
#define setRow1(M, R) setRow(M, R, 1)
#define setRow2(M, R) setRow(M, R, 2)
#define setRow3(M, R) setRow(M, R, 3)

#endif // ALLOW_FUNCTION_OVERLOAD

#endif // _MATH_FSL_H