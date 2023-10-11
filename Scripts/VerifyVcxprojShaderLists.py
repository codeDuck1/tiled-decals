#!/usr/bin/python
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

import os
import re
import sys
from typing import TextIO

scriptDirPath = os.path.dirname(os.path.abspath(__file__))
theForgePath = os.path.dirname(scriptDirPath)
missingShadersFilepath = os.path.join(scriptDirPath, "missing-shaders.txt")
dirExcludeRegex = re.compile("\.(git|vs|cache|codelite)|ThirdParty")
missingShadersPerProject = dict[str, set[str]]()
shaderListsCount = 0

def printDict(dict: dict, file: TextIO) -> None:
    for key in sorted(dict.keys()):
        print("{}:".format(key), file=file)

        for value in sorted(dict[key]):
            print("    {}".format(value), file=file)

def normalizeQuotedFilepath(string: str, rootPath: str) -> str:
    relPath = string.split("\"")[1]
    absPath = os.path.normpath(os.path.join(rootPath, relPath))
    assert(os.path.isfile(absPath))
    return absPath

def verifyVcxprojShaderList(vcxprojPath: str) -> None:
    shaderListPaths = []
    vcxprojShadersSet = set()

    with open(vcxprojPath, "r") as f:
        vcxprojDirPath = os.path.dirname(vcxprojPath)
        for line in f:
            if "ShaderList.fsl" in line:
                shaderListPaths.append(normalizeQuotedFilepath(line, vcxprojDirPath))
            elif ".fsl" in line:
                vcxprojShadersSet.add(normalizeQuotedFilepath(line, vcxprojDirPath))

    if not shaderListPaths:
        print("No ShaderList.fsl found for project", vcxprojPath)
        return

    global shaderListsCount
    shaderListsCount += len(shaderListPaths)

    for shaderListPath in shaderListPaths:
        print("Found ShaderList.fsl at", shaderListPath, "for project", vcxprojPath)
        
        with open(shaderListPath, "r") as f:
            shaderListDirPath = os.path.dirname(shaderListPath)
            vcxprojRelPath = os.path.relpath(vcxprojPath, theForgePath)

            for line in f:
                if line.lstrip().startswith("#include"):
                    shaderPath = normalizeQuotedFilepath(line, shaderListDirPath)

                    if shaderPath.endswith(".fsl") and \
                    not shaderPath in vcxprojShadersSet:
                        shaderName = os.path.basename(shaderPath)

                        if not vcxprojRelPath in missingShadersPerProject:
                            missingShadersPerProject[vcxprojRelPath] = set[str]()

                        missingShadersPerProject[vcxprojRelPath].add(shaderName)
                    
if __name__ == "__main__":
    print("Started .vcxproj ShaderList.fsl verification")

    for dirpath, dirnames, filenames in os.walk(theForgePath):
        if(dirExcludeRegex.search(dirpath)):
            print("Skipping directory:", dirpath)
            dirnames.clear()
            continue

        for filename in filenames:
            if filename.endswith(".vcxproj"):
                filepath = os.path.join(dirpath, filename)
                verifyVcxprojShaderList(filepath)

    if missingShadersPerProject:
        print("Missing shaders written to:", missingShadersFilepath)
        with open(missingShadersFilepath, "w") as f:
            printDict(missingShadersPerProject, f)
    
    if shaderListsCount == 0:
        print("No ShaderList.fsl files found. Something is wrong, fix this script: {}.".format(__file__), file=sys.stderr)
        exit(1)

    exit(len(missingShadersPerProject) != 0)
