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
import subprocess

#Script to replace a specific occurence of a string (toFind) with it's match (toReplace) accross, filenames, file content and foldernames.

#assumes it's being run from the root of The-Forge
directory = '.'

#the two lists below need to be of same length
toFind =	["01_Playback","02_Blending","03_JointAttachment","04_PartialBlending","05_AdditiveBlending","05_AddititiveBlending","07_BakedPhysics","09_MultiThread","10_Skinning","16_SphereTracing","18_Raytracing"]
toReplace = ["18_Playback","19_Blending","20_JointAttachment","21_PartialBlending","22_AdditiveBlending","22_AdditiveBlending","23_BakedPhysics","24_MultiThread","25_Skinning","16a_SphereTracing","16_Raytracing"]

def GitMove(srcPath,destPath):
	cmdList = ["git", "mv", srcPath, destPath]
	try:
		print("")
		print("Executing command: " + ' '.join(cmdList))
		print("") 
		proc = subprocess.Popen(cmdList)
		proc.wait()
		if proc.returncode != 0:
			return proc.returncode
	except Exception as ex:
		print("-------------------------------------")
		print("Failed executing command: " + ' '.join(cmdList))
		print(ex)
		print("-------------------------------------")
		return -1  #error return code
	
	return 0 #success error code
	
def ReplaceDirName(rootPath, folderName):
	for find,replace in zip(toFind,toReplace):			  
		if find in folderName:
			newdir = folderName.replace(find, replace)
			path1 = os.path.join(rootPath, folderName)
			path2 = os.path.join(rootPath, newdir)
			GitMove(path1,path2)
			#os.rename(path1, path2)

def ReplaceFileContents(rootPath, filename):
	# search and replace within files themselves
	filepath = os.path.join(rootPath, filename)
	with open(filepath, 'r') as f:
		fileContents = f.read()
		newContents = fileContents
		for find,replace in zip(toFind,toReplace):
			newContents = newContents.replace(find, replace)

		if (newContents != fileContents):
			with open(filepath, "w") as f:
				f.write(newContents)

def RenameFile(rootPath, filename):
	# rename files (ignoring file extensions)
	filename_zero, extension = os.path.splitext(filename)
	for find,replace in zip(toFind,toReplace):			  
		if find in filename_zero:
			path1 = os.path.join(rootPath, filename)
			path2 = os.path.join(rootPath, filename_zero.replace(find, replace) + extension)
			#os.rename(path1, path2)
			GitMove(path1,path2)

#recursively traverse all folders and doing the following in this order:
#Rename files
#Replace file contents
#Moving Directory 
def RecursiveWalk(folder):
	for folderName, subfolders, filenames in os.walk(folder):
		rootPath = os.path.join(os.getcwd(),folderName)
		#list of folder we don't want to process
		if ".git" in rootPath or "Art" in rootPath or "UnitTestResources" in rootPath or "Common_3" in rootPath or "Scripts" in rootPath or "Tools" in rootPath:
			continue
			
		#only process Xbox and Examples_3
		if "Examples_3" not in rootPath and "Xbox" not in rootPath:
			continue
			
		#recursively traverse subfolders DFS style
		if subfolders:
			for subfolder in subfolders:
				RecursiveWalk(subfolder)
				ReplaceDirName(rootPath, subfolder)
		
		#this should start replacing most nested matches
		for filename in filenames:
				ReplaceFileContents(rootPath, filename)
				RenameFile(rootPath, filename)


print("Starting rename")
RecursiveWalk(directory)
print("Finished renaming")