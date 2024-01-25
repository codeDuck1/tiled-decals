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

#pragma once

#include "../../Application/Config.h"

struct UIComponent;

// The `ShaderServer` is a background TCP server that accepts requests from an IDE build script to allow runtime-reloading of FSL shaders.
// This is done with networking so that `ShaderServer` can be used on all supported PC/mobile/console platforms. 
// On some platforms, running the server has several non-trivial implications that may interfere with development if the application is 
// unable and uninterested in connecting to a network (e.g. The user is prompted via a GUI to connect to a network).
// In order to allow you to disable this behaviour (and the `ShaderServer` functionality in general), this flag is provided.
// By default, `ShaderServer` is enabled and only by setting this flag to `true` can it be disabled. This is to make it as automatic as possible.
// The preferred method of enabling/disabling ShaderServer is via the `EnableShaderServer` option in the `FSLShader` IDE configuration panel.
// The application reads the options in `FSLShader` via a file that is written during the IDE build process. If the IDE doesn't support configuring
// `ShaderServer` via the `FSLShader` IDE configuration panel, then this flag is provided to allow `ShaderServer` to be disabled in all cases.

bool platformInitShaderServer(void);
void platformExitShaderServer();
void platformShaderServerRequestRecompile();
bool platformShaderServerGetBinary(const char* path, void** pByteCode, uint32_t* pByteCodeSize);
bool platformShaderServerShouldQuit(void);
void platformShaderServerAddReloadShadersButton(UIComponent* pReloadShaderComponent);
