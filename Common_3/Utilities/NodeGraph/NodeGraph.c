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

#include "./../Interfaces/INodeGraph.h"

#include "../ThirdParty/OpenSource/Nothings/stb_ds.h"
#include "../ThirdParty/OpenSource/bstrlib/bstrlib.h"

typedef struct NodeDescT
{
    int32_t     key;
    NGNodeDesc* value;
} NodeDescT;

typedef struct PortTypeDescT
{
    int32_t         key;
    NGPortTypeDesc* value;
} PortTypeDescT;

typedef struct VisitedNodeT
{
    NGNode* key;
    bool    value;
} VisitedNodeT;

// We have to use node internal to save output connections with other nodes. To make removal of nodes more faster.
typedef struct NodeInternal
{
    NGNode         mNode;
    NGConnection** ppOutputConnectionArray;
} NodeInternal;

struct NodeGraphDesc
{
    NodeDescT*     pNodeDescHashSet;
    PortTypeDescT* pPortTypeDescHashSet;
    NGNodeDesc**   ppNodeDescArray;
};

struct NodeGraphContext
{
    NodeGraphDesc* pDesc;
    NodeInternal** ppNodeArray;

    VisitedNodeT* pVisitedFlag;
    NGNode**      ppLoopStack;
};

int32_t ngGetVectorDimOfNodeType(NodeGraphBasicNode nodeType)
{
    if (nodeType < NODE_GRAPH_FLOAT || NODE_GRAPH_INT_4 < nodeType)
    {
        return -1;
    }

    int32_t dims[NODE_GRAPH_INT_4 - NODE_GRAPH_FLOAT + 1] = { 1, 2, 3, 4, 1, 2, 3, 4 };

    int32_t offsetType = nodeType - NODE_GRAPH_FLOAT;
    return dims[offsetType];
}

static void addConstNode(NodeGraphDesc* pDesc, const char* pName, NodeGraphBasicNode mType)
{
    BEGIN_REGISTER_NODE_GRAPH_DESC()
    BEGIN_REGISTER_NODE_GRAPH_NODE_TO_DESC(pDesc, pName, mType, sizeof(NGUserData128));
    ADD_OUTPUT_PORT_TO_NODE_DESC("Out", NODE_GRAPH_TYPE_VECTOR);
    END_REGISTER_NODE_GRAPH_NODE_TO_DESC(pDesc);
    END_REGISTER_NODE_GRAPH_DESC()
}

static void addBinarMathNode(NodeGraphDesc* pDesc, const char* pName, NodeGraphBasicNode mType)
{
    BEGIN_REGISTER_NODE_GRAPH_DESC()
    BEGIN_REGISTER_NODE_GRAPH_NODE_TO_DESC(pDesc, pName, mType, sizeof(NGUserData));
    ADD_INPUT_PORT_TO_NODE_DESC("A", NODE_GRAPH_TYPE_VECTOR);
    ADD_INPUT_PORT_TO_NODE_DESC("B", NODE_GRAPH_TYPE_VECTOR);
    ADD_OUTPUT_PORT_TO_NODE_DESC("Out", NODE_GRAPH_TYPE_VECTOR);
    END_REGISTER_NODE_GRAPH_NODE_TO_DESC(pDesc);
    END_REGISTER_NODE_GRAPH_DESC()
}

static void addBasicNodesToDesc(NodeGraphDesc* pDesc)
{
    BEGIN_REGISTER_NODE_GRAPH_DESC()
    REGISTER_NODE_GRAPH_TYPE_TO_DESC(pDesc, "Bool", NODE_GRAPH_TYPE_BOOL, sizeof(bool));
    REGISTER_NODE_GRAPH_TYPE_TO_DESC(pDesc, "Vector", NODE_GRAPH_TYPE_VECTOR, sizeof(uint32_t) * 4);

    BEGIN_REGISTER_NODE_GRAPH_NODE_TO_DESC(pDesc, "Constant/Toggle", NODE_GRAPH_TOGGLE, sizeof(NGUserData128));
    ADD_OUTPUT_PORT_TO_NODE_DESC("Out", NODE_GRAPH_TYPE_BOOL);
    END_REGISTER_NODE_GRAPH_NODE_TO_DESC(pDesc);

    addConstNode(pDesc, "Constant/Float", NODE_GRAPH_FLOAT);
    addConstNode(pDesc, "Constant/Float2", NODE_GRAPH_FLOAT_2);
    addConstNode(pDesc, "Constant/Float3", NODE_GRAPH_FLOAT_3);
    addConstNode(pDesc, "Constant/Float4", NODE_GRAPH_FLOAT_4);
    addConstNode(pDesc, "Constant/Int", NODE_GRAPH_INT);
    addConstNode(pDesc, "Constant/Int2", NODE_GRAPH_INT_2);
    addConstNode(pDesc, "Constant/Int3", NODE_GRAPH_INT_3);
    addConstNode(pDesc, "Constant/Int4", NODE_GRAPH_INT_4);

    addBinarMathNode(pDesc, "Math/Add", NODE_GRAPH_ADD);
    addBinarMathNode(pDesc, "Math/Sub", NODE_GRAPH_SUB);
    addBinarMathNode(pDesc, "Math/Mul", NODE_GRAPH_MUL);
    addBinarMathNode(pDesc, "Math/Div", NODE_GRAPH_DIV);

    BEGIN_REGISTER_NODE_GRAPH_NODE_TO_DESC(pDesc, "Math/Split", NODE_GRAPH_SPLIT, sizeof(NGUserData128));
    ADD_INPUT_PORT_TO_NODE_DESC("In", NODE_GRAPH_TYPE_VECTOR);
    ADD_OUTPUT_PORT_TO_NODE_DESC("X", NODE_GRAPH_TYPE_VECTOR);
    ADD_OUTPUT_PORT_TO_NODE_DESC("Y", NODE_GRAPH_TYPE_VECTOR);
    ADD_OUTPUT_PORT_TO_NODE_DESC("Z", NODE_GRAPH_TYPE_VECTOR);
    ADD_OUTPUT_PORT_TO_NODE_DESC("W", NODE_GRAPH_TYPE_VECTOR);
    END_REGISTER_NODE_GRAPH_NODE_TO_DESC(pDesc);

    BEGIN_REGISTER_NODE_GRAPH_NODE_TO_DESC(pDesc, "Math/Make Vector", NODE_GRAPH_MAKE_VECTOR, sizeof(NGUserData128));
    ADD_INPUT_PORT_TO_NODE_DESC("X", NODE_GRAPH_TYPE_VECTOR);
    ADD_INPUT_PORT_TO_NODE_DESC("Y", NODE_GRAPH_TYPE_VECTOR);
    ADD_INPUT_PORT_TO_NODE_DESC("Z", NODE_GRAPH_TYPE_VECTOR);
    ADD_INPUT_PORT_TO_NODE_DESC("W", NODE_GRAPH_TYPE_VECTOR);
    ADD_OUTPUT_PORT_TO_NODE_DESC("Out", NODE_GRAPH_TYPE_VECTOR);
    END_REGISTER_NODE_GRAPH_NODE_TO_DESC(pDesc);
    END_REGISTER_NODE_GRAPH_DESC()
}

NodeGraphDesc* ngAddNodeGraphDesc(bool addBasicNodes)
{
    NodeGraphDesc* pDesc = tf_calloc(1, sizeof(NodeGraphDesc));
    memset(pDesc, 0, sizeof(NodeGraphDesc));
    if (addBasicNodes)
    {
        addBasicNodesToDesc(pDesc);
    }
    return pDesc;
}

void ngRemoveNodeGraphDesc(NodeGraphDesc* pNGDesc)
{
    // free node descs
    {
        size_t len = hmlen(pNGDesc->pNodeDescHashSet);
        for (size_t i = 0; i < len; i++)
        {
            if (pNGDesc->pNodeDescHashSet[i].value)
            {
                tf_free(pNGDesc->pNodeDescHashSet[i].value);
            }
        }

        hmfree(pNGDesc->pNodeDescHashSet);
        arrfree(pNGDesc->ppNodeDescArray);
    }

    // free port type descs
    {
        size_t len = hmlen(pNGDesc->pPortTypeDescHashSet);
        for (size_t i = 0; i < len; i++)
        {
            if (pNGDesc->pPortTypeDescHashSet[i].value)
            {
                tf_free(pNGDesc->pPortTypeDescHashSet[i].value);
            }
        }

        hmfree(pNGDesc->pPortTypeDescHashSet);
    }
    tf_free(pNGDesc);
}

bool ngAddNodeDesc(NodeGraphDesc* pNGDesc, const NGNodeDesc* pNodeDesc)
{
    ptrdiff_t typeIdx = hmgeti(pNGDesc->pNodeDescHashSet, pNodeDesc->mType);
    ASSERT(typeIdx == -1);

    size_t size = sizeof(NGNodeDesc) + pNodeDesc->mInputPortCount * sizeof(NGPortDesc) + pNodeDesc->mOutputPortCount * sizeof(NGPortDesc);
    NGNodeDesc* pDesc = (NGNodeDesc*)tf_calloc(1, size);
    memset(pDesc, 0, size);

    *pDesc = *pNodeDesc;

    pDesc->pInputPortDesc = (NGPortDesc*)((uint8_t*)pDesc + sizeof(NGNodeDesc));
    pDesc->pOutputPortDesc = pDesc->pInputPortDesc + pDesc->mInputPortCount;
    pDesc->mNodeSize = sizeof(NodeInternal) + (sizeof(NGPort) + sizeof(NGConnection)) * pDesc->mInputPortCount +
                       sizeof(NGPort) * pDesc->mOutputPortCount + sizeof(uint32_t) * pDesc->mOutputPortCount + pDesc->mNodeUserDataSize;

    memcpy(pDesc->pInputPortDesc, pNodeDesc->pInputPortDesc, pNodeDesc->mInputPortCount * sizeof(NGPortDesc));
    memcpy(pDesc->pOutputPortDesc, pNodeDesc->pOutputPortDesc, pNodeDesc->mOutputPortCount * sizeof(NGPortDesc));

    for (uint32_t i = 0; i < pDesc->mOutputPortCount; i++)
    {
        int32_t               portType = pDesc->pOutputPortDesc[i].mType;
        const NGPortTypeDesc* portDesc = ngGetPortTypeByType(pNGDesc, portType);
        pDesc->mOutputPortDataSize += portDesc->mDataSize;
    }

    hmput(pNGDesc->pNodeDescHashSet, pDesc->mType, pDesc);
    arrpush(pNGDesc->ppNodeDescArray, pDesc);
    return true;
}

bool ngAddPortType(NodeGraphDesc* pNGDesc, const NGPortTypeDesc* pPortType)
{
    ptrdiff_t typeIdx = hmgeti(pNGDesc->pPortTypeDescHashSet, pPortType->mType);
    ASSERT(typeIdx == -1);

    NGPortTypeDesc* pDesc = (NGPortTypeDesc*)tf_calloc(1, sizeof(NGPortTypeDesc));
    *pDesc = *pPortType;

    hmput(pNGDesc->pPortTypeDescHashSet, pDesc->mType, pDesc);
    return true;
}

NodeGraphContext* ngAddNodeGraphContext(NodeGraphDesc* pNGDesc)
{
    NodeGraphContext* pCtx = tf_calloc(1, sizeof(NodeGraphContext));
    memset(pCtx, 0, sizeof(NodeGraphContext));
    pCtx->pDesc = pNGDesc;

    hmdefault(pCtx->pVisitedFlag, false);
    arrsetlen(pCtx->ppLoopStack, 0);
    return pCtx;
}

void ngRemoveNodeGraphContext(NodeGraphContext* pCtx)
{
    // to free nodes
    {
        size_t len = arrlen(pCtx->ppNodeArray);
        for (size_t i = 0; i < len; i++)
        {
            NodeInternal* pNodeInternal = pCtx->ppNodeArray[i];

            if (pNodeInternal->mNode.pDesc->pRemoveNodeCallback)
            {
                pNodeInternal->mNode.pDesc->pRemoveNodeCallback(&pNodeInternal->mNode);
            }

            arrfree(pNodeInternal->ppOutputConnectionArray);
            tf_free(pNodeInternal);
        }

        arrfree(pCtx->ppNodeArray);
    }

    hmfree(pCtx->pVisitedFlag);
    arrfree(pCtx->ppLoopStack);
    tf_free(pCtx);
}

NGNode* ngAddNode(NodeGraphContext* pCtx, int32_t type)
{
    ptrdiff_t typeIdx = hmgeti(pCtx->pDesc->pNodeDescHashSet, type);
    ASSERT(typeIdx != -1);

    NGNodeDesc*   pDesc = pCtx->pDesc->pNodeDescHashSet[typeIdx].value;
    NodeInternal* pNode = (NodeInternal*)tf_calloc(1, pDesc->mNodeSize);
    memset(pNode, 0, pDesc->mNodeSize);

    pNode->mNode.mInputPortCount = pDesc->mInputPortCount;
    pNode->mNode.mOutputPortCount = pDesc->mOutputPortCount;
    pNode->mNode.mType = pDesc->mType;
    pNode->mNode.pDesc = pDesc;

    uint8_t* pOffsetPointer = (uint8_t*)pNode + sizeof(NodeInternal);
    pNode->mNode.pInputConnections = (NGConnection*)pOffsetPointer;

    pOffsetPointer += sizeof(NGConnection) * pDesc->mInputPortCount;
    pNode->mNode.pInputPorts = (NGPort*)pOffsetPointer;

    pOffsetPointer += sizeof(NGPort) * pDesc->mInputPortCount;
    pNode->mNode.pOutputPorts = (NGPort*)pOffsetPointer;

    pOffsetPointer += sizeof(NGPort) * pDesc->mOutputPortCount;
    pNode->mNode.pOutputConnectionCounts = (uint32_t*)pOffsetPointer;

    pOffsetPointer += sizeof(uint32_t) * pDesc->mOutputPortCount;
    pNode->mNode.pUserData = (void*)pOffsetPointer;
    pNode->mNode.mUserDataSize = pDesc->mNodeUserDataSize;

    for (uint32_t i = 0; i < pDesc->mInputPortCount; i++)
    {
        NGConnection connection = { &pNode->mNode, NULL, i, 0 };
        pNode->mNode.pInputConnections[i] = connection;
        pNode->mNode.pInputPorts[i].mType = pDesc->pInputPortDesc[i].mType;

        const NGPortTypeDesc* portDesc = ngGetPortTypeByType(pCtx->pDesc, pNode->mNode.pInputPorts[i].mType);
        pNode->mNode.pInputPorts[i].mDataSize = portDesc->mDataSize;
    }

    for (uint32_t i = 0; i < pDesc->mOutputPortCount; i++)
    {
        pNode->mNode.pOutputPorts[i].mType = pDesc->pOutputPortDesc[i].mType;
        const NGPortTypeDesc* portDesc = ngGetPortTypeByType(pCtx->pDesc, pDesc->pOutputPortDesc[i].mType);
        pNode->mNode.pOutputPorts[i].mDataSize = portDesc->mDataSize;
        pNode->mNode.pOutputConnectionCounts[i] = 0;
    }

    arrpush(pCtx->ppNodeArray, pNode);

    if (pDesc->pAddNodeCallback)
    {
        pDesc->pAddNodeCallback(&pNode->mNode);
    }

    return &pNode->mNode;
}

static void removeAllOutputConnection(NodeInternal* pOutputNode, NGNode* pInputNode)
{
    ASSERT(pOutputNode);
    ASSERT(pInputNode);

    size_t len = arrlen(pOutputNode->ppOutputConnectionArray);
    for (size_t i = 0; i < len; i++)
    {
        NGConnection* connection = pOutputNode->ppOutputConnectionArray[i]; //-V595
        if (connection != NULL && connection->pInputNode == pInputNode)
        {
            connection->pOutputNode = NULL;
            connection->mOutputPortIdx = 0;
            pOutputNode->mNode.pOutputConnectionCounts[connection->mOutputPortIdx] -= 1;

            arrdel(pOutputNode->ppOutputConnectionArray, i);    //-V595
            len = arrlen(pOutputNode->ppOutputConnectionArray); //-V595
            i--;
        }
    }
}

void ngRemoveNode(NodeGraphContext* pCtx, NGNode* pNode)
{
    // remove pNode as input for other nodes
    NodeInternal* pNodeIn = (NodeInternal*)pNode;

    if (pNodeIn->mNode.pDesc->pRemoveNodeCallback)
    {
        pNodeIn->mNode.pDesc->pRemoveNodeCallback(pNode);
    }

    size_t len = arrlen(pNodeIn->ppOutputConnectionArray);
    for (size_t i = 0; i < len; i++)
    {
        NGConnection* outputConnection = pNodeIn->ppOutputConnectionArray[i];
        outputConnection->pOutputNode = NULL;
        outputConnection->mOutputPortIdx = 0;
    }
    arrfree(pNodeIn->ppOutputConnectionArray);

    // remove pNode as output for other nodes
    for (uint32_t i = 0; i < pNode->mInputPortCount; i++)
    {
        NGConnection inputConnection = pNode->pInputConnections[i];
        if (inputConnection.pOutputNode == NULL)
        {
            continue;
        }

        NodeInternal* pOutputNode = (NodeInternal*)inputConnection.pOutputNode;
        removeAllOutputConnection(pOutputNode, pNode);
    }

    // remove pNodeIn from contex array
    len = arrlen(pCtx->ppNodeArray);
    for (size_t i = 0; i < len; i++)
    {
        if (pCtx->ppNodeArray[i] == pNodeIn)
        {
            arrdel(pCtx->ppNodeArray, i);
            break;
        }
    }

    tf_free(pNodeIn);
}

static bool wouldCreateLoop(NodeGraphContext* pCtx, NGNode* from, NGNode* to)
{
    // clear visited nodes
    for (uint32_t i = 0; i < (uint32_t)arrlen(pCtx->ppNodeArray); i++)
    {
        NGNode*   pNode = &pCtx->ppNodeArray[i]->mNode;
        ptrdiff_t idx = hmgeti(pCtx->pVisitedFlag, pNode); //-V::568, 574
        if (idx == -1)
        {
            hmput(pCtx->pVisitedFlag, pNode, true);
        }
        else
        {
            pCtx->pVisitedFlag[idx].value = false;
        }
    }
    arrsetlen(pCtx->ppLoopStack, 0);
    arrpush(pCtx->ppLoopStack, to);

    while (arrlen(pCtx->ppLoopStack) != 0)
    {
        NGNode* pCurrNode = arrpop(pCtx->ppLoopStack);
        if (pCurrNode == from)
        {
            return true;
        }

        for (uint32_t i = 0; i < pCurrNode->mInputPortCount; i++)
        {
            if (pCurrNode->pInputConnections[i].pOutputNode != NULL)
            {
                NGNode*   pNext = pCurrNode->pInputConnections[i].pOutputNode;
                ptrdiff_t idx = hmgeti(pCtx->pVisitedFlag, pNext); //-V::568, 574
                if (!pCtx->pVisitedFlag[idx].value)
                {
                    arrpush(pCtx->ppLoopStack, pNext);
                }
            }
        }

        hmput(pCtx->pVisitedFlag, pCurrNode, true);
    }
    return false;
}

bool ngAddConnection(NodeGraphContext* pCtx, NGNode* pNodeOutput, uint32_t outputPortIdx, NGNode* pNodeInput, uint32_t inputPortIdx,
                     bool strictType)
{
    ASSERT(pNodeOutput != pNodeInput);
    ASSERT(pNodeOutput && pNodeOutput->mOutputPortCount > outputPortIdx);
    ASSERT(pNodeInput && pNodeInput->mInputPortCount > inputPortIdx);

    if (strictType && pNodeInput->pInputPorts[inputPortIdx].mType != pNodeOutput->pOutputPorts[outputPortIdx].mType)
    {
        return false;
    }

    if (pNodeInput->pInputConnections[inputPortIdx].pOutputNode != NULL)
    {
        ngRemoveConnection(pCtx, pNodeInput, inputPortIdx);
    }

    pNodeInput->pInputConnections[inputPortIdx].pOutputNode = pNodeOutput;
    pNodeInput->pInputConnections[inputPortIdx].mOutputPortIdx = outputPortIdx;

    NodeInternal* pOutputNodeInt = (NodeInternal*)pNodeOutput;

    pOutputNodeInt->mNode.pOutputConnectionCounts[outputPortIdx] += 1;
    arrpush(pOutputNodeInt->ppOutputConnectionArray, &pNodeInput->pInputConnections[inputPortIdx]);

    if (wouldCreateLoop(pCtx, pNodeInput, pNodeOutput))
    {
        ngRemoveConnection(pCtx, pNodeInput, inputPortIdx);
        return false;
    }
    else
    {
        return true;
    }
}

bool ngRemoveConnection(NodeGraphContext* pCtx, NGNode* pNode, uint32_t connectionIdx)
{
    UNREF_PARAM(pCtx);

    ASSERT(pNode && pNode->mInputPortCount > connectionIdx);

    NGConnection* connection = pNode->pInputConnections + connectionIdx;
    if (connection->pOutputNode == NULL)
    {
        return false;
    }
    NodeInternal* pOutputNodeInt = (NodeInternal*)connection->pOutputNode;

    size_t len = arrlen(pOutputNodeInt->ppOutputConnectionArray);
    for (size_t i = 0; i < len; i++)
    {
        NGConnection* outputConnection = pOutputNodeInt->ppOutputConnectionArray[i];
        if (outputConnection->pInputNode == pNode && outputConnection->mInputPortIdx == connectionIdx)
        {
            pOutputNodeInt->mNode.pOutputConnectionCounts[outputConnection->mOutputPortIdx] -= 1;
            arrdel(pOutputNodeInt->ppOutputConnectionArray, i);
            break;
        }
    }

    connection->mOutputPortIdx = 0;
    connection->pOutputNode = NULL;
    return true;
}

NodeGraphDesc* ngGetNodeGraphDesc(NodeGraphContext* pCtx) { return pCtx->pDesc; }

uint32_t ngGetNodeCount(NodeGraphContext* pCtx) { return (uint32_t)arrlen(pCtx->ppNodeArray); }

NGNode* ngGetNode(NodeGraphContext* pCtx, uint32_t nodeIdx) { return &pCtx->ppNodeArray[nodeIdx]->mNode; }

uint32_t ngGetNodeCountByType(NodeGraphContext* pCtx, int32_t nodeType)
{
    uint32_t count = 0;
    uint32_t len = (uint32_t)arrlen(pCtx->ppNodeArray);
    for (uint32_t i = 0; i < len; i++)
    {
        NodeInternal* node = pCtx->ppNodeArray[i];
        if (node->mNode.mType == nodeType)
        {
            count++;
        }
    }
    return count;
}

uint32_t ngGetNodeDescCount(NodeGraphDesc* pNGDesc) { return (uint32_t)arrlen(pNGDesc->ppNodeDescArray); }

const NGNodeDesc* ngGetNodeDesc(NodeGraphDesc* pNGDesc, uint32_t idx) { return pNGDesc->ppNodeDescArray[idx]; }

const NGNodeDesc* ngGetNodeDescByType(NodeGraphDesc* pNGDesc, int32_t nodeType)
{
    ptrdiff_t typeIdx = hmgeti(pNGDesc->pNodeDescHashSet, nodeType);
    if (typeIdx == -1)
    {
        return NULL;
    }

    return pNGDesc->pNodeDescHashSet[typeIdx].value;
}

const NGPortTypeDesc* ngGetPortTypeByType(NodeGraphDesc* pNGDesc, int32_t portType)
{
    ptrdiff_t typeIdx = hmgeti(pNGDesc->pPortTypeDescHashSet, portType);
    if (typeIdx == -1)
    {
        return NULL;
    }

    return pNGDesc->pPortTypeDescHashSet[typeIdx].value;
}

typedef struct NodeOutputDataT
{
    NGNode*  key;   // pointer to node
    uint32_t value; // index of node in global buffer
} NodeOutputDataT;

typedef struct AssembleFunctionT
{
    int32_t            key;
    NGAssembleFunction value;
} AssembleFunctionT;

typedef struct NodeOutputData
{
    uint8_t*           pOutputData[NODE_GRAPH_PORT_MAX];
    NGAssembleFunction pAssembleFunction;
    NGNode*            pNode;
    bool               mCalculated;
} NodeOutputData;

struct NodeGraphAssembler
{
    NodeGraphDesc*     pNodeGraphDesc;
    AssembleFunctionT* pHmAssembleFunctions;

    // temp data
    NodeOutputData*  pNodesData;             // output datas for all nodes in context
    uint8_t*         pOutputBuffer;          // buffer with data for output ports
    NodeOutputDataT* pHmPointerToIndexTable; // table to convert from pointer to index in the global buffer
    uint32_t*        pStackNodes;
};

static void constantAssembleFunction(NGAssemblerContext* pCtx)
{
    NGNode* pNode = pCtx->pNode;

    bool useFloat = (pNode->mType >= NODE_GRAPH_FLOAT && pNode->mType <= NODE_GRAPH_FLOAT_4);
    if (pNode->mType >= NODE_GRAPH_INT && pNode->mType <= NODE_GRAPH_INT_4) // we need to convert from uint to float
    {
        NGUserData128* pUserData = (NGUserData128*)pNode->pUserData;
        int*           pIntData = (int*)pUserData->mSubData; // ui writes there as int
        float          floatData[4] = { (float)pIntData[0], (float)pIntData[1], (float)pIntData[2], (float)pIntData[3] };
        memcpy(pCtx->pOutputPorts[0].pData, floatData, pCtx->pOutputPorts[0].mDataSize);
    }
    if (pNode->mType == NODE_GRAPH_TOGGLE || useFloat)
    {
        NGUserData128* pUserData = (NGUserData128*)pNode->pUserData;
        memcpy(pCtx->pOutputPorts[0].pData, pUserData->mSubData, pCtx->pOutputPorts[0].mDataSize);
    }
}

static void mathAssembleFunction(NGAssemblerContext* pCtx)
{
    float inputA[4] = { 0, 0, 0, 0 };
    float inputB[4] = { 0, 0, 0, 0 };
    float output[4] = { 0, 0, 0, 0 };
    if (pCtx->pInputPorts[0].mIsConnected)
    {
        memcpy(inputA, pCtx->pInputPorts[0].pData, pCtx->pInputPorts[0].mDataSize);
    }
    if (pCtx->pInputPorts[1].mIsConnected)
    {
        memcpy(inputB, pCtx->pInputPorts[1].pData, pCtx->pInputPorts[1].mDataSize);
    }

    if (pCtx->pNode->mType == NODE_GRAPH_ADD)
    {
        for (uint32_t i = 0; i < 4; i++)
            output[i] = inputA[i] + inputB[i];
    }
    else if (pCtx->pNode->mType == NODE_GRAPH_SUB)
    {
        for (uint32_t i = 0; i < 4; i++)
            output[i] = inputA[i] - inputB[i];
    }
    else if (pCtx->pNode->mType == NODE_GRAPH_MUL)
    {
        for (uint32_t i = 0; i < 4; i++)
            output[i] = inputA[i] * inputB[i];
    }
    else // div
    {
        for (uint32_t i = 0; i < 4; i++)
            output[i] = inputA[i] / inputB[i];
    }
    memcpy(pCtx->pOutputPorts->pData, output, pCtx->pOutputPorts->mDataSize);
}

static void splitAssembleFunction(NGAssemblerContext* pCtx)
{
    float input[4] = { 0, 0, 0, 0 };
    if (pCtx->pInputPorts[0].mIsConnected)
    {
        memcpy(input, pCtx->pInputPorts[0].pData, pCtx->pInputPorts[0].mDataSize);
    }
    for (uint32_t i = 0; i < pCtx->mOutputPortCount; i++)
    {
        memcpy(pCtx->pOutputPorts[i].pData, input + i, sizeof(float));
    }
}

static void makeVectorAssembleFunction(NGAssemblerContext* pCtx)
{
    float input[4] = { 0, 0, 0, 0 };
    for (uint32_t i = 0; i < pCtx->mInputPortCount; i++)
    {
        if (pCtx->pInputPorts[0].mIsConnected)
        {
            memcpy(input + i, pCtx->pInputPorts[i].pData, sizeof(float));
        }
    }

    memcpy(pCtx->pOutputPorts[0].pData, input, pCtx->pOutputPorts[0].mDataSize);
}

NodeGraphAssembler* ngAddNodeGraphAssembler(NodeGraphDesc* pNGDesc)
{
    NodeGraphAssembler* pAssembler = tf_calloc(1, sizeof(NodeGraphAssembler));
    memset(pAssembler, 0, sizeof(NodeGraphAssembler));
    pAssembler->pNodeGraphDesc = pNGDesc;

    ngSetAssembleFunction(pAssembler, constantAssembleFunction, NODE_GRAPH_TOGGLE);
    ngSetAssembleFunction(pAssembler, constantAssembleFunction, NODE_GRAPH_FLOAT);
    ngSetAssembleFunction(pAssembler, constantAssembleFunction, NODE_GRAPH_FLOAT_2);
    ngSetAssembleFunction(pAssembler, constantAssembleFunction, NODE_GRAPH_FLOAT_3);
    ngSetAssembleFunction(pAssembler, constantAssembleFunction, NODE_GRAPH_FLOAT_4);
    ngSetAssembleFunction(pAssembler, constantAssembleFunction, NODE_GRAPH_INT);
    ngSetAssembleFunction(pAssembler, constantAssembleFunction, NODE_GRAPH_INT_2);
    ngSetAssembleFunction(pAssembler, constantAssembleFunction, NODE_GRAPH_INT_3);
    ngSetAssembleFunction(pAssembler, constantAssembleFunction, NODE_GRAPH_INT_4);
    ngSetAssembleFunction(pAssembler, mathAssembleFunction, NODE_GRAPH_ADD);
    ngSetAssembleFunction(pAssembler, mathAssembleFunction, NODE_GRAPH_SUB);
    ngSetAssembleFunction(pAssembler, mathAssembleFunction, NODE_GRAPH_MUL);
    ngSetAssembleFunction(pAssembler, mathAssembleFunction, NODE_GRAPH_DIV);
    ngSetAssembleFunction(pAssembler, splitAssembleFunction, NODE_GRAPH_SPLIT);
    ngSetAssembleFunction(pAssembler, makeVectorAssembleFunction, NODE_GRAPH_MAKE_VECTOR);
    return pAssembler;
}

void ngRemoveNodeGraphAssembler(NodeGraphAssembler* pAssembler)
{
    hmfree(pAssembler->pHmAssembleFunctions);
    hmfree(pAssembler->pHmPointerToIndexTable);
    arrfree(pAssembler->pNodesData);
    arrfree(pAssembler->pOutputBuffer);
    arrfree(pAssembler->pStackNodes);
    tf_free(pAssembler);
}

void ngSetAssembleFunction(NodeGraphAssembler* pAssembler, NGAssembleFunction function, int32_t nodeType)
{
    hmput(pAssembler->pHmAssembleFunctions, nodeType, function);
}

void ngAssembleNodeGraph(NodeGraphAssembler* pAssembler, NodeGraphContext* pCtx, NGNode* pOutputNode, uint32_t outputSize,
                         uint8_t* pOutputData)
{
    arrsetlen(pAssembler->pNodesData, 0);

    uint32_t totalSizeOfOutputs = 0;

    uint32_t len = (uint32_t)arrlen(pCtx->ppNodeArray);

    // collect and add output data for nodes
    {
        for (uint32_t i = 0; i < len; i++)
        {
            NGNode*        pNode = &pCtx->ppNodeArray[i]->mNode;
            NodeOutputData data;
            memset(&data, 0, sizeof(NodeOutputData));
            data.pNode = pNode;

            ptrdiff_t funcIdx = hmgeti(pAssembler->pHmAssembleFunctions, pNode->mType);
            ASSERT(funcIdx != -1);
            data.pAssembleFunction = pAssembler->pHmAssembleFunctions[funcIdx].value;

            uint32_t totalSize = 0;

            for (uint32_t i2 = 0; i2 < pNode->mOutputPortCount; i2++)
            {
                totalSize += pNode->pOutputPorts[i2].mDataSize;
            }

            totalSizeOfOutputs += totalSize;
            arrpush(pAssembler->pNodesData, data);

            hmput(pAssembler->pHmPointerToIndexTable, pNode, i);
        }
    }

    arrsetlen(pAssembler->pOutputBuffer, totalSizeOfOutputs);
    memset(pAssembler->pOutputBuffer, 0, totalSizeOfOutputs);

    // put pointers for output data
    {
        uint32_t offset = 0;
        for (uint32_t i = 0; i < len; i++)
        {
            NGNode*  pNode = pAssembler->pNodesData[i].pNode;
            uint32_t outputCount = pNode->mOutputPortCount;
            for (uint32_t i2 = 0; i2 < outputCount; i2++)
            {
                pAssembler->pNodesData[i].pOutputData[i2] = pAssembler->pOutputBuffer + offset;
                offset += pNode->pOutputPorts[i2].mDataSize;
            }
        }
    }

    NGAssemblerPortData inputData[NODE_GRAPH_PORT_MAX];
    NGAssemblerPortData outputData[NODE_GRAPH_PORT_MAX];

    uint32_t outputNodeIdx = hmget(pAssembler->pHmPointerToIndexTable, pOutputNode); //-V::568, 574

    arrsetlen(pAssembler->pStackNodes, 0);
    arrpush(pAssembler->pStackNodes, outputNodeIdx);

    while (arrlen(pAssembler->pStackNodes))
    {
        uint32_t* pNodeIdx = arrback(pAssembler->pStackNodes);

        ASSERT(pNodeIdx);
        uint32_t        nodeIdx = *pNodeIdx;
        NodeOutputData* pData = pAssembler->pNodesData + nodeIdx;

        ASSERT(pData);
        if (pData->mCalculated)
        {
            arrdelback(pAssembler->pStackNodes);
            continue;
        }
        NGNode* pCurrentNode = pData->pNode;

        bool inputsIsReady = true;
        for (uint32_t i = 0; i < pCurrentNode->mInputPortCount; i++)
        {
            NGNode* pNextNode = pCurrentNode->pInputConnections[i].pOutputNode;
            if (pNextNode == NULL)
            {
                continue;
            }

            uint32_t        nextNodeIdx = hmget(pAssembler->pHmPointerToIndexTable, pNextNode); //-V::568, 574
            NodeOutputData* nextNodeData = pAssembler->pNodesData + nextNodeIdx;

            inputsIsReady &= nextNodeData->mCalculated;

            if (!nextNodeData->mCalculated)
            {
                arrpush(pAssembler->pStackNodes, nextNodeIdx);
            }
        }

        if (inputsIsReady)
        {
            for (uint32_t i = 0; i < pCurrentNode->mInputPortCount; i++)
            {
                NGNode*  pNextNode = pCurrentNode->pInputConnections[i].pOutputNode;
                uint32_t outputPortIdx = pCurrentNode->pInputConnections[i].mOutputPortIdx;

                inputData[i].mIsConnected = pNextNode != NULL;
                inputData[i].mPortIdx = i;
                inputData[i].mDataSize = pCurrentNode->pInputPorts[i].mDataSize;
                inputData[i].pData = NULL;

                if (pNextNode != NULL)
                {
                    uint32_t        nextNodeIdx = hmget(pAssembler->pHmPointerToIndexTable, pNextNode); //-V::568, 574
                    NodeOutputData* nextNodeData = pAssembler->pNodesData + nextNodeIdx;
                    inputData[i].pData = nextNodeData->pOutputData[outputPortIdx];
                }
            }

            for (uint32_t i = 0; i < pCurrentNode->mOutputPortCount; i++)
            {
                outputData[i].mDataSize = pCurrentNode->pOutputPorts[i].mDataSize;
                outputData[i].mIsConnected = true; // we don't need this info
                outputData[i].mPortIdx = i;
                outputData[i].pData = pData->pOutputData[i];
            }

            NGAssemblerContext context;
            context.pNode = pCurrentNode;
            context.mInputPortCount = pCurrentNode->mInputPortCount;
            context.pInputPorts = inputData;
            context.mOutputPortCount = pCurrentNode->mOutputPortCount;
            context.pOutputPorts = outputData;

            if (pCurrentNode == pOutputNode)
            {
                context.mOutputDataSize = outputSize;
                context.pOutputData = pOutputData;
                pData->pAssembleFunction(&context);
            }
            else
            {
                context.mOutputDataSize = 0;
                context.pOutputData = NULL;
                pData->pAssembleFunction(&context);
            }
            pData->mCalculated = true;

            arrdelback(pAssembler->pStackNodes);
        }
    }
}