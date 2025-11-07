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

#ifndef I_NODE_GRAPH_H
#define I_NODE_GRAPH_H

#include "../../Application/Config.h"
#include "../Reflection/DataTypeReflection.h"
#include "../Reflection/Serialization.h"

#ifdef __cplusplus
extern "C"
{
#endif

#define NODE_GRAPH_NAME_MAX_SIZE      128
#define NODE_GRAPH_PORT_NAME_MAX_SIZE 32
#define NODE_GRAPH_PORT_MAX           16

    typedef struct NodeGraphDesc       NodeGraphDesc;
    typedef struct NodeGraphContext    NodeGraphContext;
    typedef struct NodeGraphAssembler  NodeGraphAssembler;
    typedef struct NGAssemblerPortData NGAssemblerPortData;
    typedef struct NGAssemblerContext  NGAssemblerContext;
    typedef struct NGPortTypeDesc      NGPortTypeDesc;
    typedef struct NGPortDesc          NGPortDesc;
    typedef struct NGConnection        NGConnection;
    typedef struct NGPort              NGPort;
    typedef struct NGNodeDesc          NGNodeDesc;
    typedef struct NGNode              NGNode;

    typedef void (*NGAddNodeCallback)(NGNode* pNode);
    typedef void (*NGRemoveNodeCallback)(NGNode* pNode);
    typedef void (*NGAssembleFunction)(NGAssemblerContext* pCtx);

    struct NGConnection
    {
        NGNode*  pInputNode;
        NGNode*  pOutputNode;
        uint32_t mInputPortIdx;
        uint32_t mOutputPortIdx;
    };

    struct NGPort
    {
        int32_t  mType;
        uint32_t mDataSize;
    };

    struct NGPortDesc
    {
        char    mName[NODE_GRAPH_NAME_MAX_SIZE];
        int32_t mType;
        int32_t mReflectedMemeberIdx;
    };

    struct NGNodeDesc
    {
        char                 mName[NODE_GRAPH_NAME_MAX_SIZE];
        int32_t              mType;
        uint32_t             mInputPortCount;
        uint32_t             mOutputPortCount;
        uint32_t             mNodeSize;
        uint32_t             mOutputPortDataSize;
        NGPortDesc*          pInputPortDesc;
        NGPortDesc*          pOutputPortDesc;
        uint32_t             mNodeUserDataSize;
        TypeInfoStruct*      pReflectedUserDataInfo;
        uint32_t             mReflectedUserDataOffset;
        NGAddNodeCallback    pAddNodeCallback;
        NGRemoveNodeCallback pRemoveNodeCallback;
    };

    struct NGPortTypeDesc
    {
        char     mName[NODE_GRAPH_NAME_MAX_SIZE];
        int32_t  mType;
        uint32_t mDataSize;
    };

    struct NGNode
    {
        NGNodeDesc*   pDesc;
        NGPort*       pInputPorts;
        NGPort*       pOutputPorts;
        NGConnection* pInputConnections;       // the same amount as input ports
        uint32_t*     pOutputConnectionCounts; // the same amount as output ports
        void*         pUserData;
        int32_t       mType;
        uint32_t      mInputPortCount;
        uint32_t      mOutputPortCount;
        uint32_t      mUserDataSize;
    };

    typedef enum NodeGraphBasicNode
    {
        NODE_GRAPH_TOGGLE,
        NODE_GRAPH_FLOAT,
        NODE_GRAPH_FLOAT_2,
        NODE_GRAPH_FLOAT_3,
        NODE_GRAPH_FLOAT_4,
        NODE_GRAPH_INT,
        NODE_GRAPH_INT_2,
        NODE_GRAPH_INT_3,
        NODE_GRAPH_INT_4,
        NODE_GRAPH_ADD,
        NODE_GRAPH_SUB,
        NODE_GRAPH_MUL,
        NODE_GRAPH_DIV,
        NODE_GRAPH_SPLIT,
        NODE_GRAPH_MAKE_VECTOR,
        NODE_GRAPH_DOT,
        NODE_GRAPH_CROSS,
        NODE_GRAPH_NORMALIZE,
        NODE_GRAPH_CLAMP,
        NODE_GRAPH_SATURATE,
        NODE_GRAPH_MIN,
        NODE_GRAPH_MAX,
        NODE_GRAPH_ABS,
        NODE_GRAPH_BASIC_NODE_COUNT,
    } NodeGraphBasicNode;

    typedef enum NodeGraphBasicType
    {
        NODE_GRAPH_TYPE_BOOL,
        NODE_GRAPH_TYPE_VECTOR,
        NODE_GRAPH_BASIC_TYPE_COUNT
    } NodeGraphBasicType;

    typedef struct NGUserData
    {
        float mPosition[2];
    } NGUserData;

    typedef struct NGUserData128
    {
        NGUserData mData;
        union
        {
            uint32_t mSubData[4];
            struct
            {
                int32_t mX;
                int32_t mY;
                int32_t mZ;
                int32_t mW;
            };
        };
    } NGUserData128;

#define NODE_GRAPH_MAX_GRADIENT_KEYFRAME_COUNT 16

    typedef struct NGGradient
    {
        NGUserData mData;
        float      mKeyColors[NODE_GRAPH_MAX_GRADIENT_KEYFRAME_COUNT * 4];
        float      mKeyValues[NODE_GRAPH_MAX_GRADIENT_KEYFRAME_COUNT];
        uint32_t   mAllocatedKeyCount;
        int32_t    mSelectedKeyIdx;
    } NGGradient;

    struct NGAssemblerPortData
    {
        uint32_t mPortIdx;
        uint32_t mDataSize;
        uint8_t* pData;
        bool     mIsConnected;
    };

    struct NGAssemblerContext
    {
        NGNode*              pNode;
        NGAssemblerPortData* pInputPorts;
        NGAssemblerPortData* pOutputPorts;
        uint8_t*             pOutputData;
        uint32_t             mInputPortCount;
        uint32_t             mOutputPortCount;
        uint32_t             mOutputDataSize;
    };

    // ng - node graph

    // return -1 if it's not a vector type of node
    int32_t ngGetVectorDimOfNodeType(NodeGraphBasicNode nodeType);

    NodeGraphDesc* ngAddNodeGraphDesc(bool addBasicNodes);

    void ngRemoveNodeGraphDesc(NodeGraphDesc* pNGDesc);

    bool ngAddNodeDesc(NodeGraphDesc* pNGDesc, const NGNodeDesc* pNodeDesc);

    bool ngAddPortType(NodeGraphDesc* pNGDesc, const NGPortTypeDesc* pPortType);

    NodeGraphContext* ngAddNodeGraphContext(NodeGraphDesc* pNGDesc);

    void ngRemoveNodeGraphContext(NodeGraphContext* pCtx);

    NGNode* ngAddNode(NodeGraphContext* pCtx, int32_t type);

    NGNode* ngAddNodeByTypeName(NodeGraphContext* pCtx, const char* pName);

    void ngRemoveNode(NodeGraphContext* pCtx, NGNode* pNode);

    bool ngAddConnection(NodeGraphContext* pCtx, NGNode* pNodeOutput, uint32_t outputPortIdx, NGNode* pNodeInput, uint32_t inputPortIdx,
                         bool strictType);

    bool ngRemoveConnection(NodeGraphContext* pCtx, NGNode* pNode, uint32_t connectionIdx);

    NodeGraphDesc* ngGetNodeGraphDesc(NodeGraphContext* pCtx);

    uint32_t ngGetNodeCount(NodeGraphContext* pCtx);

    NGNode* ngGetNode(NodeGraphContext* pCtx, uint32_t nodeIdx);

    uint32_t ngGetNodeCountByType(NodeGraphContext* pCtx, int32_t nodeType);

    uint32_t ngGetNodeDescCount(NodeGraphDesc* pNGDesc);

    const NGNodeDesc* ngGetNodeDesc(NodeGraphDesc* pNGDesc, uint32_t idx);

    const NGNodeDesc* ngGetNodeDescByType(NodeGraphDesc* pNGDesc, int32_t nodeType);

    const NGPortTypeDesc* ngGetPortTypeByType(NodeGraphDesc* pNGDesc, int32_t portType);

    // assembler

    NodeGraphAssembler* ngAddNodeGraphAssembler(NodeGraphDesc* pNGDesc);

    void ngRemoveNodeGraphAssembler(NodeGraphAssembler* pAssembler);

    void ngSetAssembleFunction(NodeGraphAssembler* pAssembler, NGAssembleFunction function, int32_t nodeType);

    void ngAssembleNodeGraph(NodeGraphAssembler* pAssembler, NodeGraphContext* pCtx, NGNode* pOutputNode, uint32_t outputSize,
                             uint8_t* pOutputData);

    // reflection

    void ngSerializeNodeGraph(NodeGraphContext* pCtx, Serializer* pSerializer, const char* pNameOfGraph);

    void ngDeserializeNodeGraph(NodeGraphContext* pCtx, DeserializeResult* pDeserializeResult, const char* pNameOfGraph);

#define BEGIN_REGISTER_NODE_GRAPH_DESC()                    \
    {                                                       \
        NGPortTypeDesc defTypeDesc;                         \
        NGNodeDesc     defNodeDesc;                         \
        NGPortDesc     defInputPorts[NODE_GRAPH_PORT_MAX];  \
        NGPortDesc     defOutputPorts[NODE_GRAPH_PORT_MAX]; \
        UNREF_PARAM(defTypeDesc);                           \
        UNREF_PARAM(defNodeDesc);                           \
        UNREF_PARAM(defInputPorts);                         \
        UNREF_PARAM(defOutputPorts);

#define END_REGISTER_NODE_GRAPH_DESC() }

#define REGISTER_NODE_GRAPH_TYPE_TO_DESC(DESC, NAME, TYPE, SIZE) \
    {                                                            \
        ASSERT(strlen(NAME) < NODE_GRAPH_NAME_MAX_SIZE);         \
        memset(&defTypeDesc, 0, sizeof(NGPortTypeDesc));         \
        strcpy(defTypeDesc.mName, NAME);                         \
        defTypeDesc.mType = (int32_t)TYPE;                       \
        defTypeDesc.mDataSize = (uint32_t)SIZE;                  \
        ngAddPortType(DESC, &defTypeDesc);                       \
    }

#define BEGIN_REGISTER_NODE_GRAPH_NODE_TO_DESC(DESC, NAME, TYPE, SIZE_USER_DATA) \
    {                                                                            \
        ASSERT(strlen(NAME) < NODE_GRAPH_NAME_MAX_SIZE);                         \
        memset(&defNodeDesc, 0, sizeof(NGNodeDesc));                             \
        strcpy(defNodeDesc.mName, NAME);                                         \
        defNodeDesc.mType = (int32_t)TYPE;                                       \
        defNodeDesc.mNodeUserDataSize = (uint32_t)SIZE_USER_DATA;                \
        defNodeDesc.pInputPortDesc = defInputPorts;                              \
        defNodeDesc.pOutputPortDesc = defOutputPorts;

#define SET_ADD_NODE_CALLBACK_NODE_DESC(FUNCTION)    defNodeDesc.pAddNodeCallback = FUNCTION;
#define SET_REMOVE_NODE_CALLBACK_NODE_DESC(FUNCTION) defNodeDesc.pRemoveNodeCallback = FUNCTION;
#define SET_REFLECTED_USER_STRUCT_INFO(USER_DATA_INFO, USER_DATA_INFO_OFFSET) \
    defNodeDesc.pReflectedUserDataInfo = USER_DATA_INFO;                      \
    defNodeDesc.mReflectedUserDataOffset = USER_DATA_INFO_OFFSET;

#define ADD_INPUT_PORT_TO_NODE_DESC(NAME, TYPE)                               \
    {                                                                         \
        ASSERT(strlen(NAME) < NODE_GRAPH_NAME_MAX_SIZE);                      \
        ASSERT(defNodeDesc.mInputPortCount < NODE_GRAPH_PORT_MAX);            \
        defInputPorts[defNodeDesc.mInputPortCount].mType = (int32_t)TYPE;     \
        defInputPorts[defNodeDesc.mInputPortCount].mReflectedMemeberIdx = -1; \
        strcpy(defInputPorts[defNodeDesc.mInputPortCount].mName, NAME);       \
        defNodeDesc.mInputPortCount++;                                        \
    }

#define ADD_OUTPUT_PORT_TO_NODE_DESC(NAME, TYPE)                                \
    {                                                                           \
        ASSERT(strlen(NAME) < NODE_GRAPH_NAME_MAX_SIZE);                        \
        ASSERT(defNodeDesc.mOutputPortCount < NODE_GRAPH_PORT_MAX);             \
        defOutputPorts[defNodeDesc.mOutputPortCount].mType = (int32_t)TYPE;     \
        defOutputPorts[defNodeDesc.mOutputPortCount].mReflectedMemeberIdx = -1; \
        strcpy(defOutputPorts[defNodeDesc.mOutputPortCount].mName, NAME);       \
        defNodeDesc.mOutputPortCount++;                                         \
    }

#define ADD_INPUT_PORT_REFLECTED_MEMBER_TO_NODE_DESC_NAME(NAME)                            \
    {                                                                                      \
        for (uint32_t it = 0; it < defNodeDesc.pReflectedUserDataInfo->mMemberCount; it++) \
        {                                                                                  \
            if (strcmp(NAME, defNodeDesc.pReflectedUserDataInfo->pMembers[it].pName) == 0) \
            {                                                                              \
                ASSERT(defNodeDesc.mInputPortCount < NODE_GRAPH_PORT_MAX);                 \
                defInputPorts[defNodeDesc.mInputPortCount].mType = -1;                     \
                defInputPorts[defNodeDesc.mInputPortCount].mReflectedMemeberIdx = it;      \
                strcpy(defInputPorts[defNodeDesc.mInputPortCount].mName, "");              \
                defNodeDesc.mInputPortCount++;                                             \
                break;                                                                     \
            }                                                                              \
        }                                                                                  \
    }

#define ADD_INPUT_PORT_REFLECTED_MEMBER_TO_NODE_DESC(MEMBER) ADD_INPUT_PORT_REFLECTED_MEMBER_TO_NODE_DESC_NAME(#MEMBER)

#define END_REGISTER_NODE_GRAPH_NODE_TO_DESC(DESC) \
    ngAddNodeDesc(DESC, &defNodeDesc);             \
    }

#ifdef __cplusplus
}
#endif

#endif
