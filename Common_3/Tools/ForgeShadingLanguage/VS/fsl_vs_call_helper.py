# Copyright (c) 2017-2023 The Forge Interactive Inc.
# 
# This file is part of The-Forge
# (see https://github.com/ConfettiFX/The-Forge).
# 
# Licensed to the Apache Software Foundation (ASF) under one
# or more contributor license agreements.  See the NOTICE file
# distributed with this work for additional information
# regarding copyright ownership.  The ASF licenses this file
# to you under the Apache License, Version 2.0 (the
# "License"); you may not use this file except in compliance
# with the License.  You may obtain a copy of the License at
# 
#   http://www.apache.org/licenses/LICENSE-2.0
# 
# Unless required by applicable law or agreed to in writing,
# software distributed under the License is distributed on an
# "AS IS" BASIS, WITHOUT WARRANTIES OR CONDITIONS OF ANY
# KIND, either express or implied.  See the License for the
# specific language governing permissions and limitations
# under the License.

import os, sys

if __name__ == '__main__':

    parent_dir = os.path.sep.join(os.path.abspath(__file__).split(os.path.sep)[:-2])
    sys.path.append(parent_dir)
    from fsl import main

    assert len(sys.argv) == 9
    script, windowsSDK, dst, binary_dst, src, lang, compile, verbose, config = sys.argv

    windowsSDKPaths = windowsSDK.split(';')
    if windowsSDKPaths:
        os.environ['FSL_COMPILER_FXC'] = windowsSDKPaths[0]

    if 'Auto' == lang:
        if config.endswith('Dx11'):
            lang = 'DIRECT3D11'
        elif config.endswith('Dx'):
            lang = 'DIRECT3D12'
        elif config.endswith('Vk'):
            lang = 'VULKAN'
        elif config.endswith('GLES'):
            lang = 'GLES'
        else:
            print(src+': error FSL: Could not deduce target lang from current VS Config.')
            sys.exit(1)

    sys.argv = [
        script,
        src,
        '-d', dst,
        '-b', binary_dst,
        '-l', lang,
        '--incremental',
    ]
    if 'debug' in config.lower():
        sys.argv += ['--debug']
    if verbose=='true': sys.argv += ['--verbose']
    if compile=='true': sys.argv += ['--compile']

    sys.exit(main())