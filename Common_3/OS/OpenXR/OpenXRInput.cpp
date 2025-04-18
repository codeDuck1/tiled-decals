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

#include "../Interfaces/IOperatingSystem.h"
#include "../../Utilities/Interfaces/ILog.h"
#include "../../Utilities/Math/MathTypes.h"
#include "../Interfaces/IInput.h"
#include "../Input/InputCommon.h"

#include "OpenXRApiUtils.h"

#include "../../Utilities/Interfaces/IMemory.h"

#define GAMEPAD_INDEX          0
#define EMULATE_DPAD_THRESHOLD 0.9

struct OpenXRInputAction
{
    XrAction                 mAction;
    XrActionSuggestedBinding mBinding;
};

typedef struct OpenXRInputBindings
{
    XrActionSet       mActionSet;
    bool              mActionSetBound;
    OpenXRInputAction mButtonActions[GPAD_BTN_COUNT];
    OpenXRInputAction mAxisActions[GPAD_AXIS_COUNT];
} OpenXRInputBindings;

OpenXRInputAction CreateAction(const char* actionName, const char* actionPath, XrActionType actionType)
{
    OpenXRInputAction  result;
    XrActionCreateInfo actionCreateInfo = { XR_TYPE_ACTION_CREATE_INFO };
    actionCreateInfo.actionType = actionType;
    strcpy(actionCreateInfo.actionName, actionName);
    strcpy(actionCreateInfo.localizedActionName, actionName);
    VERIFY_OXR_CMD(xrCreateAction(pOXR->pInputBindings->mActionSet, &actionCreateInfo, &result.mAction));
    result.mBinding = { result.mAction, ToOpenXRPath(actionPath) };
    return result;
}

void CreateInputActions()
{
    // Initialize XrActions. These represent events attached to an input source. We already provide an interface to create action bindings,
    // so these will be mapped 1-1 to buttons or axes depending on their type. No high level events are handled here.
    OpenXRInputBindings* pInputBindings = pOXR->pInputBindings;
    {
        for (uint32_t i = 0; i < GPAD_BTN_COUNT; ++i)
        {
            pInputBindings->mButtonActions[i].mAction = XR_NULL_HANDLE;
        }

        for (uint32_t i = 0; i < GPAD_AXIS_COUNT; ++i)
        {
            pInputBindings->mAxisActions[i].mAction = XR_NULL_HANDLE;
        }

        pInputBindings->mButtonActions[GPAD_A - GPAD_BTN_FIRST] =
            CreateAction("gpad_a", "/user/hand/right/input/a/click", XR_ACTION_TYPE_BOOLEAN_INPUT);
        pInputBindings->mButtonActions[GPAD_B - GPAD_BTN_FIRST] =
            CreateAction("gpad_b", "/user/hand/right/input/b/click", XR_ACTION_TYPE_BOOLEAN_INPUT);
        pInputBindings->mButtonActions[GPAD_X - GPAD_BTN_FIRST] =
            CreateAction("gpad_x", "/user/hand/left/input/x/click", XR_ACTION_TYPE_BOOLEAN_INPUT);
        pInputBindings->mButtonActions[GPAD_Y - GPAD_BTN_FIRST] =
            CreateAction("gpad_y", "/user/hand/left/input/y/click", XR_ACTION_TYPE_BOOLEAN_INPUT);
        pInputBindings->mButtonActions[GPAD_START - GPAD_BTN_FIRST] =
            CreateAction("gpad_start", "/user/hand/left/input/menu/click", XR_ACTION_TYPE_BOOLEAN_INPUT);
        pInputBindings->mButtonActions[GPAD_L3 - GPAD_BTN_FIRST] =
            CreateAction("gpad_l3", "/user/hand/left/input/thumbstick/click", XR_ACTION_TYPE_BOOLEAN_INPUT);
        pInputBindings->mButtonActions[GPAD_R3 - GPAD_BTN_FIRST] =
            CreateAction("gpad_r3", "/user/hand/right/input/thumbstick/click", XR_ACTION_TYPE_BOOLEAN_INPUT);
        pInputBindings->mButtonActions[GPAD_L1 - GPAD_BTN_FIRST] =
            CreateAction("gpad_l1", "/user/hand/left/input/trigger/value", XR_ACTION_TYPE_BOOLEAN_INPUT);
        pInputBindings->mButtonActions[GPAD_R1 - GPAD_BTN_FIRST] =
            CreateAction("gpad_r1", "/user/hand/right/input/trigger/value", XR_ACTION_TYPE_BOOLEAN_INPUT);

        pInputBindings->mAxisActions[GPAD_LX - GPAD_AXIS_FIRST] =
            CreateAction("gpad_lx", "/user/hand/left/input/thumbstick/x", XR_ACTION_TYPE_FLOAT_INPUT);
        pInputBindings->mAxisActions[GPAD_LY - GPAD_AXIS_FIRST] =
            CreateAction("gpad_ly", "/user/hand/left/input/thumbstick/y", XR_ACTION_TYPE_FLOAT_INPUT);
        pInputBindings->mAxisActions[GPAD_RX - GPAD_AXIS_FIRST] =
            CreateAction("gpad_rx", "/user/hand/right/input/thumbstick/x", XR_ACTION_TYPE_FLOAT_INPUT);
        pInputBindings->mAxisActions[GPAD_RY - GPAD_AXIS_FIRST] =
            CreateAction("gpad_ry", "/user/hand/right/input/thumbstick/y", XR_ACTION_TYPE_FLOAT_INPUT);
        pInputBindings->mAxisActions[GPAD_L2 - GPAD_AXIS_FIRST] =
            CreateAction("gpad_l2", "/user/hand/left/input/squeeze/value", XR_ACTION_TYPE_FLOAT_INPUT);
        pInputBindings->mAxisActions[GPAD_R2 - GPAD_AXIS_FIRST] =
            CreateAction("gpad_r2", "/user/hand/right/input/squeeze/value", XR_ACTION_TYPE_FLOAT_INPUT);
    }

    // Suggest Touch Controller bindings, these are exclusive to Oculus although the XR runtime might map it to other devices. We just
    // support Quest, for now.
    {
        uint32_t                 totalActionCount = 0;
        XrActionSuggestedBinding bindings[GPAD_BTN_COUNT + GPAD_AXIS_COUNT];
        for (uint32_t i = 0; i < GPAD_BTN_COUNT; ++i)
        {
            if (pInputBindings->mButtonActions[i].mAction != XR_NULL_HANDLE)
            {
                bindings[totalActionCount] = pInputBindings->mButtonActions[i].mBinding;
                ++totalActionCount;
            }
        }
        for (uint32_t i = 0; i < GPAD_AXIS_COUNT; ++i)
        {
            if (pInputBindings->mAxisActions[i].mAction != XR_NULL_HANDLE)
            {
                bindings[totalActionCount] = pInputBindings->mAxisActions[i].mBinding;
                ++totalActionCount;
            }
        }

        XrInteractionProfileSuggestedBinding suggestedBindings = { XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING };
        suggestedBindings.interactionProfile = ToOpenXRPath("/interaction_profiles/oculus/touch_controller");
        suggestedBindings.countSuggestedBindings = totalActionCount;
        suggestedBindings.suggestedBindings = bindings;
        VERIFY_OXR_CMD(xrSuggestInteractionProfileBindings(pOXR->mInstance, &suggestedBindings));
    }
}

void DestroyInputActions()
{
    OpenXRInputBindings* pInputBindings = pOXR->pInputBindings;
    for (uint32_t i = 0; i < GPAD_BTN_COUNT; ++i)
    {
        if (pInputBindings->mButtonActions[i].mAction != XR_NULL_HANDLE)
        {
            xrDestroyAction(pInputBindings->mButtonActions[i].mAction);
        }
    }

    for (uint32_t i = 0; i < GPAD_AXIS_COUNT; ++i)
    {
        if (pInputBindings->mAxisActions[i].mAction != XR_NULL_HANDLE)
        {
            xrDestroyAction(pInputBindings->mAxisActions[i].mAction);
        }
    }
}

/************************************************************************/
// Platform implementation
/************************************************************************/
void platformInitInput(JNIEnv* env, jobject activity)
{
    ASSERTMSG(pOXR != NULL, "OpenXR has not been initialized");
    pOXR->pInputBindings = (OpenXRInputBindings*)tf_calloc(1, sizeof(OpenXRInputBindings));
    OpenXRInputBindings* pInputBindings = pOXR->pInputBindings;
    // Create action set, this will be the context for all input actions for the current session
    {
        XrActionSetCreateInfo actionSetCreateInfo = { XR_TYPE_ACTION_SET_CREATE_INFO };
        strcpy(actionSetCreateInfo.actionSetName, "the_forge_actions");
        strcpy(actionSetCreateInfo.localizedActionSetName, "The Forge - Actions");
        actionSetCreateInfo.priority = 0;
        VERIFY_OXR_CMD(xrCreateActionSet(pOXR->mInstance, &actionSetCreateInfo, &pInputBindings->mActionSet));
    }

    InputInitCommon();

    CreateInputActions();

    pInputBindings->mActionSetBound = false;
}

void platformExitInput(JNIEnv* env)
{
    pOXR->pInputBindings->mActionSetBound = false;
    DestroyInputActions();
    xrDestroyActionSet(pOXR->pInputBindings->mActionSet);
    if (pOXR->pInputBindings != NULL)
    {
        tf_free(pOXR->pInputBindings);
    }
}

void platformUpdateLastInputState(android_app* app)
{
    memcpy(gLastInputValues, gInputValues, sizeof(gInputValues));

    gInputValues[MOUSE_WHEEL_UP] = false;
    gInputValues[MOUSE_WHEEL_DOWN] = false;
    gInputValues[MOUSE_DX] = 0;
    gInputValues[MOUSE_DY] = 0;
}

void platformUpdateInput(android_app* app, JNIEnv* env, uint32_t width, uint32_t height, float dt)
{
    Gamepad&             gamePad = gGamepads[GAMEPAD_INDEX];
    OpenXRInputBindings* pInputBindings = pOXR->pInputBindings;

    // Attach action set to current session
    if (!pInputBindings->mActionSetBound)
    {
        XrSessionActionSetsAttachInfo actionSetsAttachInfo = { XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO };
        actionSetsAttachInfo.countActionSets = 1;
        actionSetsAttachInfo.actionSets = &pInputBindings->mActionSet;
        VERIFY_OXR_CMD(xrAttachSessionActionSets(pOXR->mSession, &actionSetsAttachInfo));
        pInputBindings->mActionSetBound = true;
        gamePad.mActive = true;
        gamePad.pName = "Oculus Touch Controller";
    }

    XrActionsSyncInfo syncInfo = { XR_TYPE_ACTIONS_SYNC_INFO };
    syncInfo.countActiveActionSets = 1;
    XrActiveActionSet activeActionSet = { pInputBindings->mActionSet, XR_NULL_PATH };
    syncInfo.activeActionSets = &activeActionSet;
    VERIFY_OXR_CMD(xrSyncActions(pOXR->mSession, &syncInfo));

    for (uint32_t i = 0; i < GPAD_BTN_COUNT; ++i)
    {
        if (pInputBindings->mButtonActions[i].mAction != XR_NULL_HANDLE)
        {
            XrActionStateGetInfo getInfo = { XR_TYPE_ACTION_STATE_GET_INFO };
            getInfo.action = pInputBindings->mButtonActions[i].mAction;
            XrActionStateBoolean state = { XR_TYPE_ACTION_STATE_BOOLEAN };
            VERIFY_OXR_CMD(xrGetActionStateBoolean(pOXR->mSession, &getInfo, &state));
            gamePad.mButtons[i] = state.currentState;
        }
    }

    for (uint32_t i = 0; i < GPAD_AXIS_COUNT; ++i)
    {
        if (pInputBindings->mAxisActions[i].mAction != XR_NULL_HANDLE)
        {
            XrActionStateGetInfo getInfo = { XR_TYPE_ACTION_STATE_GET_INFO };
            getInfo.action = pInputBindings->mAxisActions[i].mAction;
            XrActionStateFloat state = { XR_TYPE_ACTION_STATE_FLOAT };
            VERIFY_OXR_CMD(xrGetActionStateFloat(pOXR->mSession, &getInfo, &state));
            gamePad.mAxis[i] = state.currentState;
        }
    }

    // Emulate D-pad with left analog stick, since Touch Controllers don't have one
    float currentVerticalAxis = gamePad.mAxis[GPAD_LY - GPAD_AXIS_FIRST];
    float currentHorizontalAxis = gamePad.mAxis[GPAD_LX - GPAD_AXIS_FIRST];
    gamePad.mButtons[GPAD_UP - GPAD_BTN_FIRST] = currentVerticalAxis > EMULATE_DPAD_THRESHOLD;
    gamePad.mButtons[GPAD_DOWN - GPAD_BTN_FIRST] = currentVerticalAxis < -EMULATE_DPAD_THRESHOLD;
    gamePad.mButtons[GPAD_LEFT - GPAD_BTN_FIRST] = currentHorizontalAxis < -EMULATE_DPAD_THRESHOLD;
    gamePad.mButtons[GPAD_RIGHT - GPAD_BTN_FIRST] = currentHorizontalAxis > EMULATE_DPAD_THRESHOLD;

    gDeltaTime = dt;
}

void platformInputOnStart(JNIEnv* env) {}

void platformInputOnStop(JNIEnv* env) {}
