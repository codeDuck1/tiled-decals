#!/usr/bin/python
# Copyright (c) 2017-2025 The Forge Interactive Inc.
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
missingScriptsFilepath = os.path.join(scriptDirPath, "missing-scripts.txt")
theForgePath = os.path.dirname(scriptDirPath)
unitTestsPath = os.path.join(theForgePath, "Examples_3", "Unit_Tests")
unitTestsSrcPath = os.path.join(unitTestsPath, "src")
unitTestsResourcesPath = os.path.join(unitTestsPath, "UnitTestResources")
unitTestNameRegex = re.compile(r"^[0-9]+_") # this assumes all UT names start with numbers followed by an undescore
scriptNameRegex = re.compile(r"[\"\\]([\w_-]+\.lua)\"")
projectsPerUnitTest = dict[str, list[str]]()
missingScriptsPerProject = dict[str, set[str]]()
returnCode = 0

def printDict(dict: dict, file: TextIO) -> None:
    for key in sorted(dict.keys()):
        print("{}:".format(key), file=file)

        for value in sorted(dict[key]):
            print("    {}".format(value), file=file)

def findFilesWithExtension(dir: str, ext: str) -> list[str]:
    filepaths = []

    for root, dirs, files in os.walk(dir):
        for file in files:
            if file.endswith(ext):
                filepath = os.path.join(root, file)
                filepaths.append(filepath)

    return filepaths

def findScriptsMentionedInFile(filepath: str) -> list[str]:
    with open(filepath, "r") as f:
        text = f.read()
        return scriptNameRegex.findall(text)

def verifyUnitTest(unitTestName: str, unitTestPath: str) -> None:
    projectPaths: list[str]

    if unitTestName in projectsPerUnitTest:
        projectPaths = projectsPerUnitTest[unitTestName]
    else:
        for projectName in projectsPerUnitTest.keys():
            if unitTestName in projectName:
                projectPaths = projectsPerUnitTest[projectName]
                break
            
        if not projectPaths:
            print("Unit Test '{}' does not have any .vcxproj projects!".format(unitTestName), file=sys.stderr)
            global returnCode
            returnCode = 2
            return
    
    scriptNames = set[str]()

    for filepath in findFilesWithExtension(unitTestPath, ".cpp"):
        scriptNames.update(findScriptsMentionedInFile(filepath))

    for filepath in findFilesWithExtension(unitTestPath, ".lua"):
        scriptName = os.path.basename(filepath)
        scriptNames.add(scriptName)

    for projectPath in projectPaths:
        scriptNamesInProject = set[str](findScriptsMentionedInFile(projectPath))

        for scriptName in scriptNames:
            if not scriptName in scriptNamesInProject:
                projectRelPath = os.path.relpath(projectPath, theForgePath)

                if not projectRelPath in missingScriptsPerProject:
                    missingScriptsPerProject[projectRelPath] = set[str]()
                
                missingScriptsPerProject[projectRelPath].add(scriptName)

if __name__ == "__main__":
    print("Started .vcxproj scripts inclusion verification")

    # NOTE: we assume that the name of the .vcxproj is the same as the name of the folder with UT source files
    for projectPath in findFilesWithExtension(theForgePath, ".vcxproj"):
        projectFilename = os.path.basename(projectPath)
        projectName = os.path.splitext(projectFilename)[0]

        if not projectName in projectsPerUnitTest:
            projectsPerUnitTest[projectName] = list[str]()

        projectsPerUnitTest[projectName].append(projectPath)
    
    for root, dirs, files in os.walk(unitTestsSrcPath):
        for dir in dirs:
            if unitTestNameRegex.search(dir):
                dirpath = os.path.join(root, dir)
                verifyUnitTest(dir, dirpath)
        break

    if missingScriptsPerProject:
        print("Missing scripts written to:", missingScriptsFilepath)
        with open(missingScriptsFilepath, "w") as f:
            printDict(missingScriptsPerProject, f)
        returnCode = 1

    exit(returnCode)
