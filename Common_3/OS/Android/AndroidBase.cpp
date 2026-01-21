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

#include <android/configuration.h>
#include <android/log.h>
#include <android/looper.h>
#include <android/native_activity.h>
#include <android/native_window_jni.h>
#include <ctime>
#include <memory_advice/memory_advice.h>
#include <sys/system_properties.h>
#include <unistd.h>

#include "../../Application/Interfaces/IApp.h"
#include "../../Application/Interfaces/IFont.h"
#include "../../Application/Interfaces/IProfiler.h"
#include "../../Application/Interfaces/IUI.h"
#include "../../Game/Interfaces/IScripting.h"
#include "../../Graphics/Interfaces/IGraphics.h"
#include "../../Utilities/Interfaces/IFileSystem.h"
#include "../../Utilities/Interfaces/ILog.h"
#include "../../Utilities/Interfaces/IThread.h"
#include "../../Utilities/Interfaces/ITime.h"
#include "../Interfaces/IOperatingSystem.h"

#if defined(ENABLE_FORGE_RELOAD_SHADER)
#include "../../Tools/ReloadServer/ReloadClient.h"
#endif
#include "../CPUConfig.h"

#include "../../Utilities/Interfaces/IMemory.h"

static IApp*       pApp = NULL;
static WindowDesc* gWindowDesc = nullptr;
extern WindowDesc  gWindow;

static ResetDesc  gResetDescriptor = { RESET_TYPE_NONE };
static ReloadDesc gReloadDescriptor = { (ReloadType)(RELOAD_TYPE_RESIZE | RELOAD_TYPE_SHADER | RELOAD_TYPE_RENDERTARGET) };
static bool       gShutdownRequested = false;
static bool       gShowPlatformUI = true;

static ThermalStatus               gThermalStatus = THERMAL_STATUS_NONE;
static MemoryState                 gMemoryState = MEMORY_STATE_UNKNOWN;
static errorMessagePopupCallbackFn gErrorMessagePopupCallback = NULL;

/// CPU
static CpuInfo gCpu;
static OSInfo  gOsInfo = {};

RendererApi gRendererApis[RENDERER_API_COUNT] = {};

static const uint32_t MAX_REFRESH_RATE_COUNT = 32;
bool                  gRefreshRateChanged = false;
uint32_t              gSelectedRefreshRateIndex = 0;
uint32_t              gSupportedRefreshRatesCount;
float                 gSupportedRefreshRates[MAX_REFRESH_RATE_COUNT] = {};

/// UI
static UIWindowDesc gVSyncWindowDesc;
static const char*  pVSyncWindowTitle = "VSync Control";
static const char*  pVSyncCheckboxLabel = "Toggle VSync";
static const char*  pRefreshRateDrpdwnLabel = "Refresh Rate";
static const char*  gRefreshRatesNamesPtr[MAX_REFRESH_RATE_COUNT] = {};
static char         gRefreshRatesNames[MAX_REFRESH_RATE_COUNT][10] = {};
#if defined(ENABLE_FORGE_RELOAD_SHADER)
static const char* pReloadControlWindowTitle = "Reload Control";
#endif

// AndroidWindow.cpp
extern IApp* pWindowAppRef;
extern bool  windowReady;
extern bool  isActive;
extern bool  isLoaded;
extern bool  initWindowSystem(android_app* pAndroidApp, JNIEnv* pJavaEnv);
extern void  exitWindowSystem();

JNIEnv* pMainJavaEnv = {};

static jobject gActivity = {};
static bool    gBackKeyPressed = false;

//------------------------------------------------------------------------
// STATIC HELPER FUNCTIONS
//------------------------------------------------------------------------
CpuInfo* getCpuInfo() { return &gCpu; }

OSInfo* getOsInfo() { return &gOsInfo; }

void setBackKeyPressed(bool pressed) { gBackKeyPressed = pressed; }

extern "C"
{
    JNIEXPORT void JNICALL TF_ANDROID_JAVA_NATIVE_EVENT(ForgeBaseActivity, nativeThermalEvent)(JNIEnv* env, jobject obj, jint status);
    JNIEXPORT void JNICALL TF_ANDROID_JAVA_NATIVE_EVENT(ForgeBaseActivity, nativeLog)(JNIEnv* env, jobject obj, jint logLevel,
                                                                                      jstring jMessage);
    JNIEXPORT void JNICALL TF_ANDROID_JAVA_NATIVE_EVENT(ForgeBaseActivity, nativeOnAlertClosed)(JNIEnv* env, jobject obj);
    JNIEXPORT void JNICALL TF_ANDROID_JAVA_NATIVE_EVENT(ForgeBaseActivity, initializeJni)(JNIEnv* env, jobject obj);
}

void JNICALL TF_ANDROID_JAVA_NATIVE_EVENT(ForgeBaseActivity, nativeThermalEvent)(JNIEnv* env, jobject obj, jint status)
{
    const ThermalStatus thermalStatus = (ThermalStatus)status;
    ASSERT(thermalStatus >= THERMAL_STATUS_MIN && thermalStatus < THERMAL_STATUS_MAX);

    LOGF(eINFO, "Thermal status event: %s (%d)", getThermalStatusString(thermalStatus), thermalStatus);
    gThermalStatus = thermalStatus;
}

void JNICALL TF_ANDROID_JAVA_NATIVE_EVENT(ForgeBaseActivity, nativeLog)(JNIEnv* env, jobject obj, jint level, jstring jMessage)
{
    LogLevel    logLevel = (LogLevel)level;
    const char* nativeMessage = env->GetStringUTFChars(jMessage, NULL);
    LOGF(logLevel, "TheForgeJava: %s", nativeMessage);
    env->ReleaseStringUTFChars(jMessage, nativeMessage);
}

void JNICALL TF_ANDROID_JAVA_NATIVE_EVENT(ForgeBaseActivity, nativeOnAlertClosed)(JNIEnv* env, jobject obj)
{
    if (gErrorMessagePopupCallback)
    {
        gErrorMessagePopupCallback();
    }
}

void JNICALL TF_ANDROID_JAVA_NATIVE_EVENT(ForgeBaseActivity, initializeJni)(JNIEnv* env, jobject obj)
{
    JavaVM* vm = nullptr;
    if (env->GetJavaVM(&vm) == 0)
    {
        // Cache the MainActivity
        gActivity = obj;
    }
}

jobject AndroidGetActivity() { return gActivity; }

extern "C" jint AndroidAttachToCurrentThread(WindowDesc* pWindow, JNIEnv** ppEnv)
{
    ASSERT(pWindow);
    ASSERT(pWindow->handle.activity->vm);
    return pWindow->handle.activity->vm->AttachCurrentThread(ppEnv, NULL);
}

#ifdef QUEST_VR

// Shared OpenXR platform functions
extern "C"
{
    extern void InitOpenXR(struct android_app* pAndroidApp, const char* appName);
    extern void GetOpenXRRecommendedResolution(RectDesc* rect);
    extern void QueryOpenXRRefreshRates(float* outSupportedRefreshRates, uint32_t* outRefreshRatesCount, uint32_t* currentRefreshRateIndex);
    extern bool RequestOpenXRRefreshRate(float refreshRate);
    extern bool PollOpenXREvent(bool* exitRequired);
    extern void BeginOpenXRFrame();
    extern void ExitOpenXRLoader();
}

#endif

// this callback is called only for states other then MEMORYADVICE_STATE_OK.
void memoryStateWatcherCallback(MemoryAdvice_MemoryState state, void* userData)
{
    MemoryState tfState;
    switch (state)
    {
    case MEMORYADVICE_STATE_UNKNOWN:
        tfState = MEMORY_STATE_UNKNOWN;
        break;
    case MEMORYADVICE_STATE_OK:
        tfState = MEMORY_STATE_OK;
        break;
    case MEMORYADVICE_STATE_APPROACHING_LIMIT:
        tfState = MEMORY_STATE_APPROACHING_LIMIT;
        break;
    case MEMORYADVICE_STATE_CRITICAL:
        tfState = MEMORY_STATE_CRITICAL;
        break;
    default:
        tfState = MEMORY_STATE_UNKNOWN;
        break;
    }

    if (gMemoryState != tfState)
    {
        LOGF(eINFO, "Memory state change: %s (%d)", getMemoryStateString(tfState), tfState);
    }
    gMemoryState = tfState;
}

bool getBenchmarkArguments(android_app* pAndroidApp, JNIEnv* pJavaEnv, int& frameCount, char* benchmarkOutput)
{
    if (!pAndroidApp || !pAndroidApp->activity || !pAndroidApp->activity->vm || !pJavaEnv)
        return false;

    jobject me = pAndroidApp->activity->javaGameActivity;

    jclass    acl = pJavaEnv->GetObjectClass(me); // class pointer of NativeActivity
    jmethodID giid = pJavaEnv->GetMethodID(acl, "getIntent", "()Landroid/content/Intent;");
    jobject   intent = pJavaEnv->CallObjectMethod(me, giid); // Got our intent

    jclass    icl = pJavaEnv->GetObjectClass(intent); // class pointer of Intent
    jmethodID gseid = pJavaEnv->GetMethodID(icl, "getStringExtra", "(Ljava/lang/String;)Ljava/lang/String;");

    bool argumentsPassed = false;

    jstring benchmarkParam = (jstring)pJavaEnv->CallObjectMethod(intent, gseid, pJavaEnv->NewStringUTF("-b"));
    if (benchmarkParam != 0x0)
    {
        // get c string for value of parameter
        const char* benchParamCstr = pJavaEnv->GetStringUTFChars(benchmarkParam, 0);
        // convert to int.
        frameCount = (int)strtol(benchParamCstr, NULL, 10);
        // When done with it, or when you've made a copy
        pJavaEnv->ReleaseStringUTFChars(benchmarkParam, benchParamCstr);
        argumentsPassed = true;
    }

    jstring outputParam = (jstring)pJavaEnv->CallObjectMethod(intent, gseid, pJavaEnv->NewStringUTF("-o"));
    if (outputParam != 0x0)
    {
        // get c string for value of parameter
        const char* benchParamCstr = pJavaEnv->GetStringUTFChars(outputParam, 0);
        strcpy(benchmarkOutput, benchParamCstr);
        // When done with it, or when you've made a copy
        pJavaEnv->ReleaseStringUTFChars(outputParam, benchParamCstr);
        argumentsPassed = true;
    }

    return argumentsPassed;
}

void onStart(GameActivity* activity) { printf("start\b"); }

//------------------------------------------------------------------------
// OPERATING SYSTEM INTERFACE FUNCTIONS
//------------------------------------------------------------------------

void requestShutdown() { gShutdownRequested = true; }

void requestReset(const ResetDesc* pResetDesc) { gResetDescriptor = *pResetDesc; }

void requestReload(const ReloadDesc* pReloadDesc) { gReloadDescriptor = *pReloadDesc; }

void errorMessagePopup(const char* title, const char* msg, WindowHandle* handle, errorMessagePopupCallbackFn callback)
{
#if (defined(AUTOMATED_TESTING) || defined(QUEST_VR)) && !defined(BROWSERSTACK_TESTING)
    LOGF(eERROR, title);
    LOGF(eERROR, msg);
    if (callback)
    {
        callback();
    }
#else
    ASSERT(handle);
    gErrorMessagePopupCallback = callback;

    JNIEnv* jni = 0;
    handle->activity->vm->AttachCurrentThread(&jni, NULL);
    if (!jni)
    {
        return;
    }

    jclass    clazz = jni->GetObjectClass(handle->activity->javaGameActivity);
#if !defined(BROWSERSTACK_TESTING)
    jmethodID methodID = jni->GetMethodID(clazz, "showAlert", "(Ljava/lang/String;Ljava/lang/String;)V");
    if (!methodID)
    {
        LOGF(LogLevel::eERROR, "Could not find method \'showAlert\' in activity class");
        return;
    }
#else
    LOGF(eERROR, title);
    LOGF(eERROR, msg);
    jmethodID methodID = jni->GetMethodID(clazz, "showAutoDismissAlert", "(Ljava/lang/String;Ljava/lang/String;)V");
    if (!methodID)
    {
        LOGF(LogLevel::eERROR, "Could not find method \'showAutoDismissAlert\' in activity class");
        return;
    }
#endif

    jstring jTitle = jni->NewStringUTF(title);
    jstring jMessage = jni->NewStringUTF(msg);

    jni->CallVoidMethod(handle->activity->javaGameActivity, methodID, jTitle, jMessage);

    jni->DeleteLocalRef(jTitle);
    jni->DeleteLocalRef(jMessage);

#endif
}

CustomMessageProcessor sCustomProc = nullptr;
void                   setCustomMessageProcessor(CustomMessageProcessor proc) { sCustomProc = proc; }

//------------------------------------------------------------------------
// DEVICE STATUS
//------------------------------------------------------------------------

ThermalStatus getThermalStatus(void) { return gThermalStatus; }

MemoryState getMemoryState(void) { return gMemoryState; }

//------------------------------------------------------------------------
// PLATFORM LAYER CORE SUBSYSTEMS
//------------------------------------------------------------------------

bool initBaseSubsystems(IApp* app)
{
    // Not exposed in the interface files / app layer
    extern bool platformInitFontSystem();
    extern bool platformInitUserInterface();
    extern void platformInitLuaScriptingSystem();
    extern void platformInitWindowSystem(WindowDesc*);
    extern void platformInitInput(JNIEnv*, jobject);

    platformInitWindowSystem(gWindowDesc);
    pApp->pWindow = gWindowDesc;

    platformInitInput(pMainJavaEnv, gWindowDesc->handle.activity->javaGameActivity);

#ifdef ENABLE_FORGE_FONTS
    if (!platformInitFontSystem())
        return false;
#endif

#ifdef ENABLE_FORGE_UI
    if (!platformInitUserInterface())
        return false;
#endif

#ifdef ENABLE_FORGE_SCRIPTING
    platformInitLuaScriptingSystem();

#if defined(ENABLE_FORGE_SCRIPTING) && defined(AUTOMATED_TESTING)
    // Tests below are executed first, before any tests registered in IApp::Init
    const char*    sFirstTestScripts[] = { "Test_Default.lua" };
    const uint32_t numScripts = sizeof(sFirstTestScripts) / sizeof(sFirstTestScripts[0]);
    LuaScriptDesc  scriptDescs[numScripts] = {};
    for (uint32_t i = 0; i < numScripts; ++i)
    {
        scriptDescs[i].pScriptFileName = sFirstTestScripts[i];
    }
    luaDefineScripts(scriptDescs, numScripts);
#endif
#endif

    return true;
}

static void updateBaseSubsystems(android_app* app, float deltaTime, bool appDrawn)
{
    // Not exposed in the interface files / app layer
    extern void platformUpdateLuaScriptingSystem(bool appDrawn);
    extern void platformUpdateUserInterface(float deltaTime);
    extern void platformUpdateWindowSystem();
    extern void platformUpdateInput(struct android_app*, JNIEnv*, uint32_t width, uint32_t height, float dt);

    platformUpdateInput(app, pMainJavaEnv, pApp->mSettings.mWidth, pApp->mSettings.mHeight, deltaTime);

    platformUpdateWindowSystem();

#ifdef ENABLE_FORGE_SCRIPTING
    platformUpdateLuaScriptingSystem(appDrawn);
#endif

#ifdef ENABLE_FORGE_UI
    platformUpdateUserInterface(deltaTime);
#endif
}

void exitBaseSubsystems()
{
    // Not exposed in the interface files / app layer
    extern void platformExitFontSystem();
    extern void platformExitUserInterface();
    extern void platformExitLuaScriptingSystem();
    extern void platformExitWindowSystem();
    extern void platformExitInput(JNIEnv*);

    platformExitInput(pMainJavaEnv);

    platformExitWindowSystem();

#ifdef ENABLE_FORGE_UI
    platformExitUserInterface();
#endif

#ifdef ENABLE_FORGE_FONTS
    platformExitFontSystem();
#endif

#ifdef ENABLE_FORGE_SCRIPTING
    platformExitLuaScriptingSystem();
#endif
}

//------------------------------------------------------------------------
// PLATFORM LAYER USER INTERFACE
//------------------------------------------------------------------------
#ifdef ENABLE_FORGE_UI
static void toggleRefreshRateChanged(void* userData) { gRefreshRateChanged = true; }
#endif

#ifdef ENABLE_FORGE_UI
static void updatePlatformUI()
{
    if (!uiIsInitialized())
    {
        return;
    }

    if (gShowPlatformUI != pApp->mSettings.mShowPlatformUI)
    {
        gShowPlatformUI = pApp->mSettings.mShowPlatformUI;

        uiUpdateWindowVisibilityByTitle(pVSyncWindowTitle, gShowPlatformUI);
#if defined(ENABLE_FORGE_RELOAD_SHADER)
        uiUpdateWindowVisibilityByTitle(pReloadControlWindowTitle, gShowPlatformUI);
#endif
    }

    extern void platformUpdateWindowSystemUI();
    platformUpdateWindowSystemUI();

    // VSYNC CONTROL
    if (UI_WINDOW_IS_VISIBLE(uiBeginWidgetWindow(&gVSyncWindowDesc)))
    {
        uiLayoutAutoTextRows(1);
        uiCheckbox(pVSyncCheckboxLabel, &pApp->mSettings.mVSyncEnabled);

        uiLabel(pRefreshRateDrpdwnLabel, ALIGN_LEFT);
        int selectedRefreshRate =
            UI_WIDGET_GET_SELECTED(uiDropdown(gRefreshRatesNamesPtr, gSupportedRefreshRatesCount, gSelectedRefreshRateIndex));
        if (gSelectedRefreshRateIndex != (uint32_t)selectedRefreshRate)
        {
            ASSERT(selectedRefreshRate >= 0);
            gSelectedRefreshRateIndex = (uint32_t)selectedRefreshRate;
            toggleRefreshRateChanged(NULL);
        }
    }
    uiEndWidgetWindow();

#if defined(ENABLE_FORGE_RELOAD_SHADER)
    platformUpdateReloadClientUI();
#endif
}
#endif

void setupPlatformUI(int32_t width, int32_t height)
{
#ifdef ENABLE_FORGE_UI
    // WINDOW AND RESOLUTION CONTROL
    extern void platformSetupWindowSystemUI(IApp*);
    platformSetupWindowSystemUI(pApp);

    // VSYNC CONTROL
    gVSyncWindowDesc.pWindowTitle = pVSyncWindowTitle;
    gVSyncWindowDesc.mStartPos = vec2(width * 0.4f, height * 0.90f);
    gVSyncWindowDesc.mStartSize = vec2(600.0f, 550.0f);
    gVSyncWindowDesc.mFlags = UI_WINDOW_MINIMIZABLE | UI_WINDOW_MOVABLE | UI_WINDOW_SCALABLE | UI_WINDOW_BORDER | UI_WINDOW_INIT_HEIGHT_FIT;

    LuaWidgetVariableDesc luaVarDesc;
    luaVarDesc.pLabel = pVSyncCheckboxLabel;
    luaVarDesc.mWidgetType = WIDGET_TYPE_CHECKBOX;
    luaVarDesc.pBool = &pApp->mSettings.mVSyncEnabled;
    luaRegisterWidgetVariable(&luaVarDesc);

    luaVarDesc.pLabel = pRefreshRateDrpdwnLabel;
    luaVarDesc.mWidgetType = WIDGET_TYPE_DROPDOWN;
    luaVarDesc.pUint = &gSelectedRefreshRateIndex;
    luaRegisterWidgetVariable(&luaVarDesc);
    LuaWidgetFunctionDesc luaFuncDesc;
    luaFuncDesc.pLabel = pRefreshRateDrpdwnLabel;
    luaFuncDesc.mType = LUA_WIDGET_FUNCTION_ON_EDITED;
    luaFuncDesc.pFunc = toggleRefreshRateChanged;
    luaFuncDesc.pFuncData = NULL;
    luaRegisterWidgetFunction(&luaFuncDesc);

    for (uint32_t i = 0; i < gSupportedRefreshRatesCount; ++i)
    {
        snprintf(gRefreshRatesNames[i], TF_ARRAY_COUNT(gRefreshRatesNames[0]), "%f", gSupportedRefreshRates[i]);
        gRefreshRatesNamesPtr[i] = gRefreshRatesNames[i];
    }

#if defined(ENABLE_FORGE_RELOAD_SHADER)
    // RELOAD CONTROL
    UIWindowDesc uiDesc = {};
    uiDesc.pWindowTitle = pReloadControlWindowTitle;
    uiDesc.mStartPos = vec2(width * 0.6f, height * 0.90f);
    uiDesc.mStartSize = vec2(600.0f, 550.0f);
    uiDesc.mFlags = UI_WINDOW_MINIMIZABLE | UI_WINDOW_MOVABLE | UI_WINDOW_SCALABLE | UI_WINDOW_MINIMIZABLE | UI_WINDOW_BORDER |
                    UI_WINDOW_INIT_HEIGHT_FIT;

    platformSetupReloadClientUI(&uiDesc);
#endif

    // MICROPROFILER UI
    toggleProfilerMenuUI(true);

    static const char* apiNames[RENDERER_API_COUNT] = {};
    uint32_t           apiIndex[RENDERER_API_COUNT] = {};
    uint32_t           apiNameCount = 0;

#if defined(VULKAN)
    apiNames[apiNameCount] = "Vulkan";
    gRendererApis[apiNameCount] = RENDERER_API_VULKAN;
    apiIndex[RENDERER_API_VULKAN] = apiNameCount;
    ++apiNameCount;
#endif

#if defined(ENABLE_FORGE_SCRIPTING) && defined(AUTOMATED_TESTING)
    // Tests below are executed last, after tests registered in IApp::Init have executed
    const char*    sLastTestScripts[] = { "Test_API_Switching.lua" };
    const uint32_t numScripts = sizeof(sLastTestScripts) / sizeof(sLastTestScripts[0]);
    LuaScriptDesc  scriptDescs[numScripts] = {};
    for (uint32_t i = 0; i < numScripts; ++i)
    {
        scriptDescs[i].pScriptFileName = sLastTestScripts[i];
    }
    luaDefineScripts(scriptDescs, numScripts);
#endif
#else
    UNREF_PARAM(width);
    UNREF_PARAM(height);
#endif
}

void processAllEvents(android_app* app, bool* windowReady, int* cancelationToken)
{
    ASSERT(app);
    ASSERT(windowReady);
    ASSERT(cancelationToken);

    while (!(*cancelationToken))
    {
        // Used to poll the events in the main loop
        int                  events;
        android_poll_source* source;
        if (ALooper_pollAll(*windowReady ? 1 : 0, NULL, &events, (void**)&source) >= 0)
        {
            if (source != NULL)
                source->process(app, source);
        }
    }
}

void queryAndSetRefreshRates(JNIEnv* pJNI, android_app* android_app)
{
    ASSERT(pJNI != NULL);

    GameActivity* activity = android_app->activity;

    jclass      cls = pJNI->GetObjectClass(activity->javaGameActivity);
    jmethodID   methodID = pJNI->GetMethodID(cls, "getSupportedRefreshRates", "()[F");
    jfloatArray refreshRates = (jfloatArray)pJNI->CallObjectMethod(activity->javaGameActivity, methodID);

    if (refreshRates != NULL)
    {
        int32_t rrLength = (int32_t)pJNI->GetArrayLength(refreshRates);
        jfloat* pRefreshRates = pJNI->GetFloatArrayElements(refreshRates, NULL);
        rrLength = min((int32_t)MAX_REFRESH_RATE_COUNT, rrLength);

        for (int32_t i = 0; i < rrLength; ++i)
        {
            gSupportedRefreshRates[gSupportedRefreshRatesCount++] = (float)pRefreshRates[i];
        }
        pJNI->ReleaseFloatArrayElements(refreshRates, pRefreshRates, 0);
    }

    pJNI->DeleteLocalRef(refreshRates);
}

void getSupportedRefreshRates(float** pOutRefreshRates, int32_t* outCount)
{
    *pOutRefreshRates = gSupportedRefreshRates;
    *outCount = gSupportedRefreshRatesCount;
}

void setRefreshRate(JNIEnv* pJNI, android_app* android_app, float refreshRateInMs)
{
    ASSERT(pJNI != NULL);

    GameActivity* activity = android_app->activity;
    jobject       surfaceHandle = ANativeWindow_toSurface(pJNI, android_app->window);

    jclass    cls = pJNI->GetObjectClass(activity->javaGameActivity);
    jmethodID methodID = pJNI->GetMethodID(cls, "setRefreshRate", "(Landroid/view/Surface;F)V");
    pJNI->CallVoidMethod(activity->javaGameActivity, methodID, surfaceHandle, refreshRateInMs);

    pJNI->DeleteLocalRef(surfaceHandle);
}

//------------------------------------------------------------------------
// APP ENTRY POINT
//------------------------------------------------------------------------

// AndroidWindow.cpp
extern void handleMessages(WindowDesc*);
extern void handle_cmd(android_app*, int32_t);

static void OnBackKeyPressed(android_app* app)
{
    JNIEnv* jni = 0;
    app->activity->vm->AttachCurrentThread(&jni, NULL);
    if (!jni)
    {
        app->activity->vm->DetachCurrentThread();
        return;
    }

    jclass    clazz = jni->GetObjectClass(app->activity->javaGameActivity);
    jmethodID methodID = jni->GetMethodID(clazz, "onBackKeyPressed", "()V");
    if (!methodID)
    {
        LOGF(LogLevel::eERROR, "Could not find method \'onBackKeyPressed\' in activity class");
        return;
    }
    jni->CallVoidMethod(app->activity->javaGameActivity, methodID);
    app->activity->vm->DetachCurrentThread();
}

static void HandleInputEvent(struct android_app* app)
{
    // Quest input is handled by OpenXR
#ifndef QUEST_VR
    extern void platformHandleInputEvents(struct android_app*);
    platformHandleInputEvents(app);
#endif
}

int          IApp::argc;
const char** IApp::argv;

#if defined(QUEST_VR)
static inline bool QuestKeyFilter(const GameActivityKeyEvent* event)
{
    // Return false to let the system handle volume buttons (filters them out of your buffer)
    if (AKEYCODE_HOME == event->keyCode || AKEYCODE_VOLUME_UP == event->keyCode || AKEYCODE_VOLUME_DOWN == event->keyCode)
    {
        return false;
    }
    // Return true to receive all other keys (like Back, Gamepad buttons, etc.)
    return true;
}
#endif

int AndroidMain(void* param, IApp* app)
{
    if (!initMemAlloc(app->GetName()))
    {
        while (0 > __android_log_print(ANDROID_LOG_ERROR, "The-Forge", "Error starting application"))
            ;
        return EXIT_FAILURE;
    }

    struct android_app* android_app = (struct android_app*)param;

    // This is needed for controller events to be passed to paddleboat as motion events.
    android_app_set_motion_event_filter(android_app, NULL);
#if defined(QUEST_VR)
    // Don't try to handle the Home, Volume Up and Volume Down buttons.
    android_app_set_key_event_filter(android_app, QuestKeyFilter);
#else
    android_app_set_key_event_filter(android_app, NULL);
#endif

    FileSystemInitDesc fsDesc = {};
    fsDesc.pPlatformData = android_app->activity;
    fsDesc.pAppName = app->GetName();
    if (!initFileSystem(&fsDesc))
    {
        while (0 > __android_log_print(ANDROID_LOG_ERROR, "The-Forge", "Error starting application"))
            ;
        return EXIT_FAILURE;
    }

    initLog(app->GetName(), DEFAULT_LOG_LEVEL);

    snprintf(gOsInfo.osName, 256, "Android");
    bool knownVersion = __system_property_get("ro.build.version.sdk", gOsInfo.osVersion);
    bool knownModel = __system_property_get("ro.product.model", gOsInfo.osDeviceName);
    LOGF(LogLevel::eINFO, "Operating System: %s. Version: %s. Device Name: %s.", gOsInfo.osName,
         knownVersion ? gOsInfo.osVersion : "Unknown Version", knownModel ? gOsInfo.osDeviceName : "Unknown Model");

    android_app->activity->vm->AttachCurrentThread(&pMainJavaEnv, NULL);

    // Set the callback to process system events
    gWindow.handle.type = WINDOW_HANDLE_TYPE_ANDROID;
    gWindow.handle.activity = android_app->activity;
    gWindow.handle.configuration = android_app->config;
    gWindow.cursorCaptured = false;
    gWindowDesc = &gWindow;

    android_app->onAppCmd = handle_cmd;
    pApp = app;
    pWindowAppRef = app;

    MemoryAdvice_ErrorCode code = MemoryAdvice_init(pMainJavaEnv, gWindow.handle.activity->javaGameActivity);
    if (code == MEMORYADVICE_ERROR_OK)
    {
        code = MemoryAdvice_registerWatcher(1000.0f, memoryStateWatcherCallback, NULL);
        gMemoryState = MEMORY_STATE_OK;
        if (code != MEMORYADVICE_ERROR_OK)
        {
            LOGF(eWARNING, "Unable to register Memory Advice watcher.");
        }
    }

    // Used for automated testing, if enabled app will exit after DEFAULT_AUTOMATION_FRAME_COUNT (240) frames
#ifdef AUTOMATED_TESTING
    uint32_t testingFrameCount = 0;
    uint32_t targetFrameCount = DEFAULT_AUTOMATION_FRAME_COUNT;
#endif

    initCpuInfo(&gCpu, pMainJavaEnv);

    IApp::Settings* pSettings = &pApp->mSettings;
    HiresTimer      deltaTimer;
    initHiresTimer(&deltaTimer);

    if (!initWindowSystem(android_app, pMainJavaEnv))
        return EXIT_FAILURE;

    pSettings->mMonitorIndex = 0;
    RectDesc rect = {};
#if defined(QUEST_VR)
    InitOpenXR(android_app, pApp->GetName());
    GetOpenXRRecommendedResolution(&rect);
#else
    getRecommendedResolution(&rect);
#endif // QUEST_VR

    pSettings->mWidth = getRectWidth(&rect);
    pSettings->mHeight = getRectHeight(&rect);

#ifdef AUTOMATED_TESTING
    int  frameCountArgs;
    char benchmarkOutput[1024] = { "\0" };
    bool benchmarkArgs = getBenchmarkArguments(android_app, pMainJavaEnv, frameCountArgs, &benchmarkOutput[0]);
    if (benchmarkArgs)
    {
        pSettings->mBenchmarking = true;
        targetFrameCount = frameCountArgs;
    }
#endif

    // Set the callback to process input events

    if (!initBaseSubsystems(pApp))
    {
        abort();
    }

    if (!pApp->Init())
    {
        if (pApp->mUnsupported)
        {
            android_app->onAppCmd = NULL;
            static int popupClosed = 0;
            errorMessagePopup("Application unsupported", pApp->pUnsupportedReason ? pApp->pUnsupportedReason : "", &pApp->pWindow->handle,
                              []() { popupClosed = 1; });
            processAllEvents(android_app, &windowReady, &popupClosed);

#ifdef AUTOMATED_TESTING
            sleep(5); // logcat may "reorder" messages, this can break testing with apps that very quickly open and exit
#endif

            GameActivity_finish(android_app->activity);
            processAllEvents(android_app, &windowReady, &android_app->destroyRequested);

            exitLog();
#ifdef AUTOMATED_TESTING
            while (0 > __android_log_print(ANDROID_LOG_INFO, "The-Forge", "Success terminating application"))
                ;
#endif
            exit(0);
        }
        abort();
    }

#if defined(QUEST_VR)
    QueryOpenXRRefreshRates(gSupportedRefreshRates, &gSupportedRefreshRatesCount, &gSelectedRefreshRateIndex);
#else
    // Query supported refresh rates
    queryAndSetRefreshRates(pMainJavaEnv, android_app);
#endif // QUEST
    setupPlatformUI(pSettings->mWidth, pSettings->mHeight);

    pSettings->mInitialized = true;

#ifdef AUTOMATED_TESTING
    if (pSettings->mBenchmarking)
    {
        setAggregateFrames(targetFrameCount / 2);
    }
#endif

    bool baseSubsystemAppDrawn = false;
    bool quit = false;

    while (!quit)
    {
        extern void platformUpdateLastInputState(struct android_app*);
        platformUpdateLastInputState(android_app);

        // Used to poll the events in the main loop
        int                  events;
        android_poll_source* source;

        if (ALooper_pollAll(windowReady ? 1 : 0, NULL, &events, (void**)&source) >= 0)
        {
            if (source != NULL)
            {
                source->process(android_app, source);
            }
        }

        HandleInputEvent(android_app);

#if defined(QUEST_VR)
        bool xrSessionStarted = PollOpenXREvent(&gShutdownRequested);

        bool isNotShuttingDown = !(gShutdownRequested || android_app->destroyRequested);
        if (isNotShuttingDown && !xrSessionStarted)
        {
            usleep(250); // Throttle the next call to Poll since XrWaitFrame is not called
            continue;
        }
#endif

        float deltaTime = getHiresTimerSeconds(&deltaTimer, true);
        // if framerate appears to drop below about 6, assume we're at a breakpoint and simulate 20fps.
        if (deltaTime > 0.15f)
            deltaTime = 0.05f;

#if defined(AUTOMATED_TESTING)
        // Used to keep screenshot results consistent across CI runs
        deltaTime = AUTOMATION_FIXED_FRAME_TIME;
#endif

        handleMessages(&gWindow);

        if (gBackKeyPressed)
        {
            OnBackKeyPressed(android_app);
            gBackKeyPressed = false;
        }

        if (gShutdownRequested && !android_app->destroyRequested)
        {
            GameActivity_finish(android_app->activity);
            pApp->mSettings.mQuit = true;
            continue;
        }

#ifdef QUEST_VR
        if (xrSessionStarted)
        {
            BeginOpenXRFrame();
        }
#endif

        // UPDATE BASE INTERFACES
        updateBaseSubsystems(android_app, deltaTime, baseSubsystemAppDrawn);
        baseSubsystemAppDrawn = false;

        if (isActive && isLoaded && gResetDescriptor.mType != RESET_TYPE_NONE)
        {
            gReloadDescriptor.mType = (ReloadType)(RELOAD_TYPE_RESIZE | RELOAD_TYPE_SHADER | RELOAD_TYPE_RENDERTARGET);

            pApp->Unload(&gReloadDescriptor);
            pApp->Exit();

            exitBaseSubsystems();
            pSettings->mInitialized = false;

            {
                if (!initBaseSubsystems(pApp))
                {
                    abort();
                }

                Timer t;
                initTimer(&t);
                if (!pApp->Init())
                {
                    if (pApp->mUnsupported)
                    {
                        android_app->onAppCmd = NULL;
                        static int popupClosed = 0;
                        errorMessagePopup("Application unsupported", pApp->pUnsupportedReason ? pApp->pUnsupportedReason : "",
                                          &pApp->pWindow->handle, []() { popupClosed = 1; });
                        processAllEvents(android_app, &windowReady, &popupClosed);

#ifdef AUTOMATED_TESTING
                        sleep(5); // logcat may "reorder" messages, this can break testing with apps that very quickly open and exit
#endif

                        GameActivity_finish(android_app->activity);
                        processAllEvents(android_app, &windowReady, &android_app->destroyRequested);

                        exitLog();
#ifdef AUTOMATED_TESTING
                        while (0 > __android_log_print(ANDROID_LOG_INFO, "The-Forge", "Success terminating application"))
                            ;
#endif
                        exit(0);
                    }
                    abort();
                }

                setupPlatformUI(pSettings->mWidth, pSettings->mHeight);
                pSettings->mInitialized = true;

                if (!pApp->Load(&gReloadDescriptor))
                {
                    abort();
                }
                gReloadDescriptor.mType = (ReloadType)0;

                LOGF(LogLevel::eINFO, "Application Reset %fms", getTimerMSec(&t, false) / 1000.0f);
            }

            gResetDescriptor.mType = RESET_TYPE_NONE;
            continue;
        }

        if (isActive && isLoaded && gReloadDescriptor.mType)
        {
            Timer t;
            initTimer(&t);

            pApp->Unload(&gReloadDescriptor);

            if (!pApp->Load(&gReloadDescriptor))
            {
                abort();
            }

            LOGF(LogLevel::eINFO, "Application Reload %fms", getTimerMSec(&t, false) / 1000.0f);
            gReloadDescriptor.mType = (ReloadType)0;
            continue;
        }

        if (!windowReady || !isActive)
        {
            if (android_app->destroyRequested)
            {
                quit = true;
                pApp->mSettings.mQuit = true;
            }

            if (isLoaded && !windowReady)
            {
                gReloadDescriptor.mType = (ReloadType)(RELOAD_TYPE_RESIZE | RELOAD_TYPE_SHADER | RELOAD_TYPE_RENDERTARGET);
                pApp->Unload(&gReloadDescriptor);
                isLoaded = false;
            }
#ifndef QUEST_VR
            // When rendering in VR, we should still perform the rendering loop since the application will still be rendered in the
            // background. Input is disabled by the runtime since the app is not in focus.
            usleep(1);
            continue;
#endif
        }

        if (windowReady)
        {
#ifdef ENABLE_FORGE_UI
            updatePlatformUI();
            extern void updateProfilerUI();
            updateProfilerUI();
#endif

            // UPDATE APP
            pApp->Update(deltaTime);
            // Skip the frame we are changing refresh rate
            // Ensure no reload types have been requested in Update() before proceeding to Draw()
            if (!gRefreshRateChanged && !gReloadDescriptor.mType)
            {
                pApp->Draw();
                baseSubsystemAppDrawn = true;
            }
        }

#if defined(ENABLE_FORGE_RELOAD_SHADER)
        platformUpdateReloadClient();
#endif

#ifdef AUTOMATED_TESTING
        extern bool gAutomatedTestingScriptsFinished;
        // wait for the automated testing if it hasn't managed to finish in time
        if (gAutomatedTestingScriptsFinished && testingFrameCount >= targetFrameCount)
        {
            GameActivity_finish(android_app->activity);
            pApp->mSettings.mQuit = true;
        }
        testingFrameCount++;
#endif

        if (gRefreshRateChanged)
        {
            gRefreshRateChanged = false;

            // Set fixed refresh rate..
#if defined(QUEST_VR)
            RequestOpenXRRefreshRate(gSupportedRefreshRates[gSelectedRefreshRateIndex]);
#else
            setRefreshRate(pMainJavaEnv, android_app, gSupportedRefreshRates[gSelectedRefreshRateIndex]);
#endif // QUEST_VR
        }
    }

#ifdef AUTOMATED_TESTING
    if (pSettings->mBenchmarking)
    {
        dumpBenchmarkData(pSettings, benchmarkOutput, pApp->GetName());
        dumpProfileData(benchmarkOutput, targetFrameCount);
    }
#endif

    gReloadDescriptor.mType = (ReloadType)(RELOAD_TYPE_RESIZE | RELOAD_TYPE_SHADER | RELOAD_TYPE_RENDERTARGET);
    if (isLoaded)
        pApp->Unload(&gReloadDescriptor);

    pApp->Exit();

    exitBaseSubsystems();

#if defined(QUEST_VR)
    ExitOpenXRLoader();
#endif

    exitWindowSystem();

    exitLog();

    exitFileSystem();

    exitMemAlloc();

#ifdef AUTOMATED_TESTING
    while (0 > __android_log_print(ANDROID_LOG_INFO, "The-Forge", "Success terminating application"))
        ;
#endif

    exit(0);
}
