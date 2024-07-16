/*
 * Copyright (c) 2017-2024 The Forge Interactive Inc.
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

#include <android_native_app_glue.h>
#include <android/input.h>

#include "../Input/InputCommon.h"

#include "../../Utilities/Interfaces/IMemory.h"

static constexpr uint32_t AKEYCODE_COUNT = AKEYCODE_PROFILE_SWITCH + 1;
static InputEnum          gKeyCodeMap[AKEYCODE_COUNT] = {};
static InputEnum          gGamepadKeyCodeMap[AKEYCODE_COUNT] = {};

static void MapKeyCodes()
{
    for (uint8_t i = 0; i < 26; ++i)
    {
        gKeyCodeMap[AKEYCODE_A + i] = (InputEnum)(K_A + i);
    }

    for (uint8_t i = 0; i < 10; ++i)
    {
        gKeyCodeMap[AKEYCODE_0 + i] = (InputEnum)(K_0 + i);
    }

    gKeyCodeMap[AKEYCODE_ENTER] = K_ENTER;
    gKeyCodeMap[AKEYCODE_ESCAPE] = K_ESCAPE;
    gKeyCodeMap[AKEYCODE_DEL] = K_BACKSPACE;
    gKeyCodeMap[AKEYCODE_TAB] = K_TAB;
    gKeyCodeMap[AKEYCODE_SPACE] = K_SPACE;
    gKeyCodeMap[AKEYCODE_MINUS] = K_MINUS;
    gKeyCodeMap[AKEYCODE_EQUALS] = K_EQUAL;
    gKeyCodeMap[AKEYCODE_LEFT_BRACKET] = K_LEFTBRACKET;
    gKeyCodeMap[AKEYCODE_RIGHT_BRACKET] = K_RIGHTBRACKET;
    gKeyCodeMap[AKEYCODE_BACKSLASH] = K_BACKSLASH;
    gKeyCodeMap[AKEYCODE_SEMICOLON] = K_SEMICOLON;
    gKeyCodeMap[AKEYCODE_APOSTROPHE] = K_APOSTROPHE;
    gKeyCodeMap[AKEYCODE_GRAVE] = K_GRAVE;
    gKeyCodeMap[AKEYCODE_COMMA] = K_COMMA;
    gKeyCodeMap[AKEYCODE_PERIOD] = K_PERIOD;
    gKeyCodeMap[AKEYCODE_SLASH] = K_SLASH;
    gKeyCodeMap[AKEYCODE_POUND] = INPUT_NONE;
    gKeyCodeMap[AKEYCODE_STAR] = INPUT_NONE;
    gKeyCodeMap[AKEYCODE_CAPS_LOCK] = K_CAPSLOCK;
    gKeyCodeMap[AKEYCODE_F1] = K_F1;
    gKeyCodeMap[AKEYCODE_F2] = K_F2;
    gKeyCodeMap[AKEYCODE_F3] = K_F3;
    gKeyCodeMap[AKEYCODE_F4] = K_F4;
    gKeyCodeMap[AKEYCODE_F5] = K_F5;
    gKeyCodeMap[AKEYCODE_F6] = K_F6;
    gKeyCodeMap[AKEYCODE_F7] = K_F7;
    gKeyCodeMap[AKEYCODE_F8] = K_F8;
    gKeyCodeMap[AKEYCODE_F9] = K_F9;
    gKeyCodeMap[AKEYCODE_F10] = K_F10;
    gKeyCodeMap[AKEYCODE_F11] = K_F11;
    gKeyCodeMap[AKEYCODE_F12] = K_F12;
    gKeyCodeMap[AKEYCODE_INSERT] = K_INS;
    gKeyCodeMap[AKEYCODE_HOME] = K_HOME;
    gKeyCodeMap[AKEYCODE_PAGE_UP] = K_PGUP;
    gKeyCodeMap[AKEYCODE_FORWARD_DEL] = K_DEL;
    gKeyCodeMap[AKEYCODE_PAGE_DOWN] = K_PGDN;
    gKeyCodeMap[AKEYCODE_DPAD_RIGHT] = K_RIGHTARROW;
    gKeyCodeMap[AKEYCODE_DPAD_LEFT] = K_LEFTARROW;
    gKeyCodeMap[AKEYCODE_DPAD_DOWN] = K_DOWNARROW;
    gKeyCodeMap[AKEYCODE_DPAD_UP] = K_UPARROW;
    gKeyCodeMap[AKEYCODE_NUM_LOCK] = K_KP_NUMLOCK;
    gKeyCodeMap[AKEYCODE_NUMPAD_DIVIDE] = K_KP_SLASH;
    gKeyCodeMap[AKEYCODE_NUMPAD_MULTIPLY] = K_KP_STAR;
    gKeyCodeMap[AKEYCODE_NUMPAD_SUBTRACT] = K_KP_MINUS;
    gKeyCodeMap[AKEYCODE_NUMPAD_ADD] = K_KP_PLUS;
    gKeyCodeMap[AKEYCODE_NUMPAD_ENTER] = K_KP_ENTER;
    gKeyCodeMap[AKEYCODE_NUMPAD_1] = K_KP_END;
    gKeyCodeMap[AKEYCODE_NUMPAD_2] = K_KP_DOWNARROW;
    gKeyCodeMap[AKEYCODE_NUMPAD_3] = K_KP_PGDN;
    gKeyCodeMap[AKEYCODE_NUMPAD_4] = K_KP_LEFTARROW;
    gKeyCodeMap[AKEYCODE_NUMPAD_5] = K_KP_NUMPAD_5;
    gKeyCodeMap[AKEYCODE_NUMPAD_6] = K_KP_RIGHTARROW;
    gKeyCodeMap[AKEYCODE_NUMPAD_7] = K_KP_HOME;
    gKeyCodeMap[AKEYCODE_NUMPAD_8] = K_KP_UPARROW;
    gKeyCodeMap[AKEYCODE_NUMPAD_9] = K_KP_PGUP;
    gKeyCodeMap[AKEYCODE_NUMPAD_0] = K_KP_INS;
    gKeyCodeMap[AKEYCODE_NUMPAD_DOT] = K_KP_DEL;
    gKeyCodeMap[AKEYCODE_NUMPAD_EQUALS] = K_KP_EQUALS;
    gKeyCodeMap[AKEYCODE_NUMPAD_LEFT_PAREN] = INPUT_NONE;
    gKeyCodeMap[AKEYCODE_NUMPAD_RIGHT_PAREN] = INPUT_NONE;
    gKeyCodeMap[AKEYCODE_CTRL_LEFT] = K_LCTRL;
    gKeyCodeMap[AKEYCODE_SHIFT_LEFT] = K_LSHIFT;
    gKeyCodeMap[AKEYCODE_ALT_LEFT] = K_LALT;
    gKeyCodeMap[AKEYCODE_CTRL_RIGHT] = K_RCTRL;
    gKeyCodeMap[AKEYCODE_SHIFT_RIGHT] = K_RSHIFT;
    gKeyCodeMap[AKEYCODE_ALT_RIGHT] = K_RALT;
    gKeyCodeMap[AKEYCODE_MENU] = K_MENU;
    gKeyCodeMap[AKEYCODE_SCROLL_LOCK] = K_SCROLLLOCK;

    gKeyCodeMap[AKEYCODE_BREAK] = K_PAUSE;
    gKeyCodeMap[AKEYCODE_SYSRQ] = K_PRINTSCREEN;

    gGamepadKeyCodeMap[AKEYCODE_DPAD_UP] = GPAD_UP;
    gGamepadKeyCodeMap[AKEYCODE_DPAD_DOWN] = GPAD_DOWN;
    gGamepadKeyCodeMap[AKEYCODE_DPAD_LEFT] = GPAD_LEFT;
    gGamepadKeyCodeMap[AKEYCODE_DPAD_RIGHT] = GPAD_RIGHT;
    gGamepadKeyCodeMap[AKEYCODE_BUTTON_START] = GPAD_START;
    gGamepadKeyCodeMap[AKEYCODE_BACK] = GPAD_BACK;
    gGamepadKeyCodeMap[AKEYCODE_BUTTON_L1] = GPAD_L1;
    gGamepadKeyCodeMap[AKEYCODE_BUTTON_R1] = GPAD_R1;
    gGamepadKeyCodeMap[AKEYCODE_BUTTON_THUMBL] = GPAD_L3;
    gGamepadKeyCodeMap[AKEYCODE_BUTTON_THUMBR] = GPAD_R3;
    gGamepadKeyCodeMap[AKEYCODE_BUTTON_A] = GPAD_A;
    gGamepadKeyCodeMap[AKEYCODE_BUTTON_B] = GPAD_B;
    gGamepadKeyCodeMap[AKEYCODE_BUTTON_X] = GPAD_X;
    gGamepadKeyCodeMap[AKEYCODE_BUTTON_Y] = GPAD_Y;
}
/************************************************************************/
// Data
/************************************************************************/
// #TODO: Add Paddleboat
/************************************************************************/
// Touch
/************************************************************************/
#if defined(ENABLE_FORGE_TOUCH_INPUT)
#include "../Input/TouchInput.h"
#endif
/************************************************************************/
// Gamepad
/************************************************************************/
static void ProcessGamepadMotion(AInputEvent* event)
{
    Gamepad& gpad = gGamepads[0];
    gpad.mActive = true;
    gpad.mAxis[GPAD_LX - GPAD_AXIS_FIRST] = AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_X, 0);
    gpad.mAxis[GPAD_LY - GPAD_AXIS_FIRST] = -AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_Y, 0);
    gpad.mAxis[GPAD_RX - GPAD_AXIS_FIRST] = AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_Z, 0);
    gpad.mAxis[GPAD_RY - GPAD_AXIS_FIRST] = -AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_RZ, 0);
    gpad.mAxis[GPAD_L2 - GPAD_AXIS_FIRST] = AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_LTRIGGER, 0);
    gpad.mAxis[GPAD_R2 - GPAD_AXIS_FIRST] = AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_RTRIGGER, 0);
    GamepadPostProcess(0);
}
/************************************************************************/
// Keyboard
/************************************************************************/
static void ProcessKey(AInputEvent* event)
{
    int32_t         keyCode = AKeyEvent_getKeyCode(event);
    int32_t         action = AKeyEvent_getAction(event);
    const InputEnum btn = (keyCode >= 0 && keyCode < TF_ARRAY_COUNT(gGamepadKeyCodeMap)) ? gGamepadKeyCodeMap[keyCode] : INPUT_NONE;
    const bool      pressed = AKEY_EVENT_ACTION_DOWN == action;

    if (btn != INPUT_NONE)
    {
        Gamepad& gpad = gGamepads[0];
        gpad.mButtons[btn - GPAD_BTN_FIRST] = pressed;
        gpad.mActive = true;
        return;
    }
    else
    {
        const InputEnum key = (keyCode >= 0 && keyCode < TF_ARRAY_COUNT(gKeyCodeMap)) ? gKeyCodeMap[keyCode] : INPUT_NONE;
        if (key != INPUT_NONE)
        {
            gInputValues[key] = pressed;
        }
    }
}
/************************************************************************/
// Platform implementation
/************************************************************************/
void platformInitInput()
{
    MapKeyCodes();

#if defined(ENABLE_FORGE_TOUCH_INPUT)
    ResetTouchEvents();
    gVirtualJoystickLeft.mActive = true;
    gVirtualJoystickRight.mActive = true;
#endif

    InputInitCommon();
}

void platformExitInput() {}

void platformUpdateLastInputState(android_app* app)
{
    for (InputPortIndex portIndex = 0; portIndex < MAX_GAMEPADS; ++portIndex)
    {
        GamepadUpdateLastState(portIndex);
    }

    memcpy(gLastInputValues, gInputValues, sizeof(gInputValues));

    gInputValues[MOUSE_WHEEL_UP] = false;
    gInputValues[MOUSE_WHEEL_DOWN] = false;
    gInputValues[MOUSE_DX] = 0;
    gInputValues[MOUSE_DY] = 0;
}

void platformUpdateInput(android_app* app, uint32_t width, uint32_t height, float dt)
{
#if defined(ENABLE_FORGE_TOUCH_INPUT)
    // Touch events
    ProcessTouchEvents(width, height, dt);

    // Update mouse
    gInputValues[MOUSE_X] = gCursorPos[0];
    gInputValues[MOUSE_Y] = gCursorPos[1];
#endif

    gDeltaTime = dt;
}

void platformInputEvent(struct android_app* app, AInputEvent* event)
{
    int32_t    type = AInputEvent_getType(event);
    int32_t    source = AInputEvent_getSource(event);
    const bool joystick = (source & AINPUT_SOURCE_JOYSTICK);
    const bool gamepad = (source & AINPUT_SOURCE_GAMEPAD);
    const bool touchscreen = (source & (AINPUT_SOURCE_TOUCHSCREEN | AINPUT_SOURCE_STYLUS));
    const bool mouse = (source & AINPUT_SOURCE_MOUSE);
    const bool keyboard = (source & AINPUT_SOURCE_KEYBOARD);

    if (!joystick && !gamepad && !touchscreen && !keyboard && !mouse)
    {
        return;
    }

    if (AINPUT_EVENT_TYPE_KEY == type)
    {
        if (joystick || gamepad || keyboard)
        {
            ProcessKey(event);
        }
    }
    else if (AINPUT_EVENT_TYPE_MOTION == type)
    {
        int32_t action = AMotionEvent_getAction(event);
        int32_t motionAction = action & AMOTION_EVENT_ACTION_MASK;
        // Treat tap as click
        if (touchscreen || mouse)
        {
            int32_t pointerIndex = (action & AMOTION_EVENT_ACTION_POINTER_INDEX_MASK) >> AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT;

            if (AMOTION_EVENT_ACTION_DOWN == motionAction || AMOTION_EVENT_ACTION_UP == motionAction)
            {
                static int32_t previousButtonState = 0;
                int32_t        buttonState = AMotionEvent_getButtonState(event);

                const bool pressed = (AMOTION_EVENT_ACTION_DOWN == motionAction);
                if (!pressed)
                {
                    buttonState = previousButtonState;
                }
                if (!buttonState || (buttonState & AMOTION_EVENT_BUTTON_PRIMARY))
                {
                    gInputValues[MOUSE_1] = pressed;
                }
                if (buttonState & AMOTION_EVENT_BUTTON_SECONDARY)
                {
                    gInputValues[MOUSE_2] = pressed;
                }
                if (buttonState & AMOTION_EVENT_BUTTON_TERTIARY)
                {
                    gInputValues[MOUSE_3] = pressed;
                }

                previousButtonState = buttonState;
            }
            if (AMOTION_EVENT_ACTION_SCROLL == motionAction)
            {
                float scroll = AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_VSCROLL, pointerIndex);
                if (scroll > 0.0f)
                {
                    gInputValues[MOUSE_WHEEL_UP] = true;
                }
                else
                {
                    gInputValues[MOUSE_WHEEL_DOWN] = true;
                }
            }
        }

#if defined(ENABLE_FORGE_TOUCH_INPUT)
        if (touchscreen)
        {
            const uint32_t maxPointerCount = 8;

            int32_t    pointerIndex = INT32_MAX;
            TouchPhase phase;

            switch (motionAction)
            {
            case AMOTION_EVENT_ACTION_DOWN:
            case AMOTION_EVENT_ACTION_POINTER_DOWN:
            {
                pointerIndex = (action & AMOTION_EVENT_ACTION_POINTER_INDEX_MASK) >> AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT;
                phase = TOUCH_BEGAN;
                break;
            }
            case AMOTION_EVENT_ACTION_MOVE:
            {
                const uint32_t pointerCount = AMotionEvent_getPointerCount(event);
                for (uint32_t i = 0; (i < pointerCount) && (i < maxPointerCount); ++i)
                {
                    int32_t    pointerId = AMotionEvent_getPointerId(event, i);
                    int32_t    x = (int32_t)(AMotionEvent_getX(event, i));
                    int32_t    y = (int32_t)(AMotionEvent_getY(event, i));
                    TouchEvent touch = {};
                    touch.mId = pointerId;
                    touch.mPhase = TOUCH_MOVED;
                    touch.mPos[0] = x;
                    touch.mPos[1] = y;
                    AddTouchEvent(touch);
                }
                break;
            }
            case AMOTION_EVENT_ACTION_CANCEL:
            case AMOTION_EVENT_ACTION_UP:
            case AMOTION_EVENT_ACTION_POINTER_UP:
            {
                pointerIndex = (action & AMOTION_EVENT_ACTION_POINTER_INDEX_MASK) >> AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT;
                phase = TOUCH_ENDED;
                break;
            }
            }

            if (pointerIndex != INT32_MAX)
            {
                int32_t    pointerId = AMotionEvent_getPointerId(event, pointerIndex);
                int32_t    x = (int32_t)(AMotionEvent_getX(event, pointerIndex));
                int32_t    y = (int32_t)(AMotionEvent_getY(event, pointerIndex));
                TouchEvent touch = {};
                touch.mId = pointerId;
                touch.mPhase = phase;
                touch.mPos[0] = x;
                touch.mPos[1] = y;
                AddTouchEvent(touch);
            }
        }
#endif
        else if ((joystick || gamepad) && (AMOTION_EVENT_ACTION_MOVE == motionAction))
        {
            ProcessGamepadMotion(event);
        }
    }
}
