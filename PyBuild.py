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
import os.path
from pathlib import Path
import shutil  #Used for deleting files within subdirectories
import fnmatch #Checks for matching expression in name
import time    #used for timing process in case one hangs without crashing
import platform #Used for determining running OS
import subprocess #Used for spawning processes
import sys        #system module
import argparse #Used for argument parsing
import traceback
import signal #used for handling ctrl+c keyboard interrupt
import xml.etree.ElementTree as ET  #used for parsing XML ubuntu project file
import shutil #used for deleting directories
import re # Used for retrieving console IP
import json
import base64
import io
import zipfile
import traceback  # Used to capture callstacks and detect nested calls to ShouldRunStep()
import glob
import re
import multiprocessing

#create global variable for interrupt handler
setDefines = False
setMemTracker = False
sanitizers_cleanup = False
arguments = None

successfulBuilds = [] #holds all successfull builds
failedBuilds = [] #holds all failed builds

successfulTests = [] #holds all successfull tests
failedTests = [] #holds all failed tests

maxIdleTime = 120  #2 minutes of max idle time with cpu usage null
benchmarkFiles = {}

# Appium does not work on OSX < 11, disabled until we are testing on more modern macOS versions
USING_APPIUM = True
BROWSERSTACK_MAX_CONCURRENT_PHONES = 5

# On Python 3.9 and above __file__ is already the absolute path,
# using this apporach for backwards compatibility
THE_FORGE_ABSOLUTE_PATH = os.path.dirname(os.path.abspath(__file__))

sanitizer_UTs = {
	"06_MaterialPlayground",
	"09_LightShadowPlayground",
	"36_AlgorithmsAndContainers",
	"Visibility_Buffer",
	"Aura",
	"Ephemeris"
}

supported_bs_trigger_types = ["LOCAL", "INTERACTIVE", "MANUAL", "AUTOTIMER"]

lastStepRan = None
uniqueStepIds = set()  # Detect duplicate steps and error out
def ShouldRunStep(uniqueStepId):
	global lastStepRan

	if (arguments.printsteps or arguments.runstep != ""):
		if uniqueStepId in uniqueStepIds:
			raise Exception(f'PyBuild: Duplicate "unique" step id "{uniqueStepId}" detected! This code path is not compatible with --printsteps or --runstep!')

		uniqueStepIds.add(uniqueStepId)

		if arguments.printsteps:
			print(f'PyBuild: Recording step: "{uniqueStepId}"', file=sys.stderr)
			print(uniqueStepId, file=sys.stdout)
			return False
		elif arguments.runstep != "":
			if arguments.runstep == uniqueStepId:
				# print(f'PyBuild: Matched step specified with --runstep: "{uniqueStepId}"', file=sys.stderr)
				lastStepRan = uniqueStepId
				return True
			else:
				# print(f'PyBuild: Skipping step due to mismatch with --runstep: "{uniqueStepId}"', file=sys.stderr)
				return False

	# Neither --printsteps or --runstep were specified, so run everything
	return True

config_file_args = [
	('memtracking', 'ENABLE_MEMORY_TRACKING'),
	('logging', 'ENABLE_LOGGING'),
	('forge-scripting', 'ENABLE_FORGE_SCRIPTING'),
	('forge-ui', 'ENABLE_FORGE_UI'),
	('forge-fonts', 'ENABLE_FORGE_FONTS'),
	('zip-filesystem', 'ENABLE_ZIP_FILESYSTEM'),
	('screenshot', 'ENABLE_SCREENSHOT'),
	('profiler', 'ENABLE_PROFILER'),
]

def GetUTNameFromPath(utPath):
	pathSplit = re.findall(r"[0-9]{2}[a-zA-Z]*_[a-zA-Z]+|Visibility_Buffer2|Visibility_Buffer|Aura|Ephemeris|RTGI|PixelPuzzle_2|NRC", utPath)
	if(len(pathSplit) > 0):
		return pathSplit[0]
	else:
		return None

def GetScreenshotPaths(basePath, utPath, config, device, browserstack=False, phoneName=""):
	#get the full path to the results UT directory
	resultsUTDirectory = os.path.join(basePath, utPath, 'Screenshots')
	platformName = ""

	systemOS = platform.system()

	if systemOS.lower() == "darwin":
		print(f'GetScreenshotPaths(Darwin): os.uname().machine = {os.uname().machine}')
		if device == "ios":
			platformName = "iOS"
		elif os.uname().machine == "arm64":
			platformName = "MacOS_arm64"
		else:
			platformName = "MacOS"
	elif systemOS.lower() == "linux" or systemOS.lower() == "linux2":
		platformName = "Linux"
	elif systemOS.lower() == "windows":
		if device == "orbis":
			platformName = "Orbis"
		elif device == "prospero":
			platformName = "Prospero"
		elif device == "xbox":
			platformName = "Xbox"
		elif device == "switch":
			platformName = "Switch"
		elif device == "android":
			platformName = "Android"
		elif device == "quest":
			platformName = "Quest"
		else:
			platformName = "Windows"

	utName = GetUTNameFromPath(utPath)

	if browserstack:
		referenceImageDir = "BrowserstackReferenceImages"
		platformName = os.path.join(platformName, phoneName)
	else:
		referenceImageDir = "JenkinsReferenceImages"

	#get the path to the reference UT directory
	referenceUTDirectory = os.path.join(os.path.dirname(basePath), referenceImageDir, platformName, utName)

	# note(charlie): special case when the ut39 is the remote server
	# version. Then we need to compare with remote server screenshots.
	# This will need to change once we have automated testing for
	# connecting a client as well. Right now this is the bare minimum.
	if "39_particlesystem" in utName.lower() and "RemoteServer" in utPath:
		referenceUTDirectory = os.path.join(os.path.dirname(basePath), 'JenkinsReferenceImages', platformName, "39_ParticleSystem_Server")

	return resultsUTDirectory, referenceUTDirectory, platformName, utName

def TestScreenshots(basePath, utPath, conf, device, useIgnoreCmp = False, ignoreCmp = "", phoneName="", browserstack=False) -> bool:
	if arguments is not None and arguments.fslanalysisonly:
		return True
	
	print()
	print("-------------------------------------")
	print("-------Screenshot test results-------")
	print("-------------------------------------")

	from skimage import io as skio, img_as_ubyte, exposure
	from skimage.metrics import structural_similarity as ssim, peak_signal_noise_ratio as psnr
	from skimage.transform import rescale, resize, downscale_local_mean
	from skimage.util import compare_images
	import numpy

	result = True

	utName = GetUTNameFromPath(utPath)
	if utName is None:
		print("No UT found at this path")
		print("Path", utPath)
		return True

	psnrThreshold = 70.0

	# TODO: Remove special cases once fixed - see issue #753 for details
	systemOS = platform.system().lower()
	print(f'Unit test name: {utName.lower()}, systemOS: {systemOS}')
	if device == "switch":
		psnrThreshold = 40.0  # Switch has a few random pixels
	if utName.lower() == "06_materialplayground" and device == "xbox":
		psnrThreshold = 20.0
	if utName.lower() == "15a_visibilitybufferoit" and (device == "macos" or systemOS == "linux" or systemOS == "linux2" or systemOS == "windows"):
		psnrThreshold = 20.0
	if utName.lower() == "10_screenspacereflections":
		psnrThreshold = 25.0  # SSR is often nondeterministic
	if utName.lower() == "21_animations" and device == "ios":
		psnrThreshold = 55.0  # A couple aliasing pixels on the joint "spheres"
	if utName.lower() == '09_lightshadowplayground' and ( device == "macos" or device == "ios" ):
		psnrThreshold = 60.0
	if utName.lower() == '39_particlesystem':
		psnrThreshold = 50.0 # OIT is not deterministic with very high amounts of overlapping surfaces
	if ( utName.lower() == '09_lightshadowplayground' or utName.lower() == 'visibility_buffer' or utName.lower() == 'visibility_buffer2' ) and ( device == "macos" ):  # mac intel has driver glitches showing up with MSAA
		psnrThreshold = 25.0
	if ( utName.lower() == 'visibility_buffer' or utName.lower() == '09_lightshadowplayground' ) and ( device == "quest" ):
		psnrThreshold = 50 # Alpha tested geometry appears to render with jittering, so several green pixels shift around in-between runs.
	if ( utName.lower() == 'rtgi' ):
		psnrThreshold = 30 # Animated shadow + noise + animated troopers uses delta time, so not deterministic
	if browserstack:
		psnrThreshold = 20.0

	systemOS = platform.system()

	resultsUTDirectory, referenceUTDirectory, platformName, utName = GetScreenshotPaths(basePath, utPath, conf, device, browserstack, phoneName)
	print(f'Screenshot dirs - results: `{resultsUTDirectory}` reference: `{referenceUTDirectory}`')
	#add a directory to collect all images failed and diffs.
	resultsImagesDir = os.path.join(basePath, "Results")
	failedImagesDir   = os.path.join(resultsImagesDir, "Diffs", platformName)
	shotImagesDir    = os.path.join(resultsImagesDir, "Screenshots", platformName, utName)
	if not os.path.exists(failedImagesDir):
		os.makedirs(failedImagesDir)
	if not os.path.exists(shotImagesDir):
		os.makedirs(shotImagesDir)

	#Skip these images because of an issue with quest UI: Issue number-#1231
	skipImgs = [
		"MSAA0_UI", "MSAA2_UI", "MSAA4_UI"
	]
	resultNameSuffix = "";
	#compare images. loop on all images in the ref directory.
	#find images with same name. if not found return false
	refImgsList = os.listdir(referenceUTDirectory) if os.path.exists(referenceUTDirectory) else []
	for img in refImgsList:
		# skip reference with ignore keywords if using ignore
		if useIgnoreCmp and ignoreCmp in img:
			continue
		if any(skipImg in img for skipImg in skipImgs):
			continue
		print("Testing image: ", img)
		refImagePath = os.path.join(referenceUTDirectory, img)
		outputImagePath = os.path.join(resultsUTDirectory, img)

		if(os.path.isfile(outputImagePath) == False):
			print("\tFAILED: missing", outputImagePath)
			result = False
			continue

		refImage = skio.imread(refImagePath)
		outputImage = skio.imread(outputImagePath)
		if refImage.shape != outputImage.shape:
			# test for an alt sized version of the image
			imgNameSplit = img.split('.')
			sizedImg = imgNameSplit[0] + "_" + str(outputImage.shape[0]) + "_" + str(outputImage.shape[1]) + '.' + imgNameSplit[1]
			sizedPath = os.path.join(os.path.dirname(basePath), 'JenkinsReferenceImages', platformName, "_AltRes", utName)
			sizedImagePath = os.path.join(sizedPath, sizedImg)
			altSizeSuccess = False

			if os.path.isdir(sizedPath) and os.path.isfile(sizedImagePath):
				sizedImage = skio.imread(sizedImagePath)
				if sizedImage.shape == outputImage.shape:
					altSizeSuccess = True
					refImage = sizedImage
					refImagePath = sizedImagePath
				else:
					print(f"\tFAILED: dimensions mismatch for {sizedImagePath}! refImage.shape = {sizedImage.shape}, outputImage.shape = {outputImage.shape}")
			else:
				print(f"\t{sizedPath} and {sizedImagePath}")
				print(f"\tFAILED: path? {os.path.isdir(sizedPath)} file? {os.path.isfile(sizedImagePath)}")

			if altSizeSuccess == False:
				print(f"\tFAILED: dimensions mismatch for {outputImagePath}! refImage.shape = {refImage.shape}, outputImage.shape = {outputImage.shape}")
				result = False
				continue

		# Disable numpy warnings about division by zero, happens in PSNR logic when refImage and outputImage are exactly identical
		numpy.seterr(divide='ignore', invalid='ignore')

		sk_img_diff = compare_images(refImage, outputImage, method='diff')
		different_pixel_count = numpy.count_nonzero(sk_img_diff)

		#note(charlie) When building ut39 as remoteserver, we need the
		# name of the written files to be different, otherwise they
		# collide with regular ut39 screenshots
		if "39_particlesystem" in utName.lower() and "RemoteServer" in utPath:
			resultNameSuffix += "_server";

		if different_pixel_count > 0:
			print(f'\t{different_pixel_count} pixels are different.')
			sk_psnr_result = psnr(refImage, outputImage)
			print(f'\tPSNR: {sk_psnr_result}')
			sk_ssim_result = ssim(refImage, outputImage, data_range=refImage.max() - refImage.min(), channel_axis=2)
			print(f'\tSSIM: {sk_ssim_result}')

			if sk_psnr_result < psnrThreshold:
				always_pass_pixel_count = 16
				if different_pixel_count < always_pass_pixel_count:
					print(f'\tScreenshot test for with image {img} WOULD HAVE FAILED PSNR threshold {psnrThreshold}, but since it had less than {always_pass_pixel_count} different pixels, it passed testing anyway.')
				else:
					print(f'\tFAILED: {img} is below UT PSNR threshold {psnrThreshold} with {different_pixel_count} different pixels.')
					result = False

			diffFileName = os.path.join(failedImagesDir, img)
			print(f'\tSaving image diff to {diffFileName}')
			sk_img_diff = exposure.rescale_intensity(sk_img_diff)  # Make it more obvious where the differences are
			skio.imsave(diffFileName, img_as_ubyte(sk_img_diff), check_contrast=False)

			build_url = os.environ.get('BUILD_URL', 'NotJenkins')
			print(f'\tAfter this platform finishes, these links will be valid:')
			print(f'\tResult: {build_url}artifact/Results/Screenshots/{platformName}/{utName}/{img.replace(".png", resultNameSuffix + ".png")}')
			print(f'\tDiff:   {build_url}artifact/Results/Diffs/{platformName}/{img+resultNameSuffix}')

		else:
			print(f'\tOutput screenshot is a 100% identical match with reference image.')

	# Copy all screenshots to output directory (so that it can be archived by Jenkins)
	outputImages = os.listdir(resultsUTDirectory) if os.path.exists(resultsUTDirectory) else []
	referenceImageSet = set(refImgsList)
	for outputImage in outputImages:
		#skip other UT screenshots and other files
		if outputImage.endswith(".png") == False:
			continue
		if outputImage.startswith(utName) == False:
			continue
		# Copy screenshot to artifacts directory
		outputImagePath = os.path.join(resultsUTDirectory, outputImage)
		print("Archiving:", outputImagePath)
		shutil.copy(outputImagePath, os.path.join(shotImagesDir, outputImage.replace(".png", resultNameSuffix + ".png")))
		# Check if an image is not part of the reference set.
		if outputImage not in referenceImageSet and outputImage.lower().endswith(".png"):
			referenceImageRepo = "JenkinsReferenceImages"
			if browserstack:
				referenceImageRepo = "BrowserstackReferenceImages"
			print("FAILED:", outputImage, "not in reference set. Add it to ", referenceImageRepo)
			result = False

	print("-------------------------------------")
	print("-------------------------------------")
	print()

	return result

def invokeAnalysis(basePath: str, jsonPath: str, utName: str):
	subprocess.run([sys.executable, os.path.join(basePath, 'Common_3/Tools/ForgeShadingLanguage/analysis.py'), jsonPath, utName])

def TestFSLAnalysis(basePath, utPath, conf, device):
	result = True
	print("-------------------------------------")
	print("FSL Analysis")
	print()

	utName = GetUTNameFromPath(utPath)
	if utName is None:
		print("No UT found at this path")
		print("Path", utPath)
		return True

	_, referencePath, platformName, utName = GetScreenshotPaths(basePath, utPath, conf, device)
	
	utNameClean = utName
	remoteServer = False
	if "39_particlesystem" in utName.lower() and "RemoteServer" in utPath:
		utName += "_Server"
		remoteServer = True
		print("Detected remote server, patching unit test name")

	# Disable analysis test on unsupported platforms
	supportedPlatforms = ['Orbis', 'Prospero', 'Xbox', 'Android', 'Windows', 'Switch', 'Quest']
	if platformName not in supportedPlatforms:
		print("WARNING: No support for FSL analysis on this platform!")
		return True

	referencePath = referencePath.replace("BrowserstackReferenceImages", "JenkinsReferenceImages")
	referenceJson = os.path.join(os.path.dirname(referencePath), 'FSLAnalysis', f'{utName}.json')
	print(f"Baseline: {referenceJson}")

	analysisPath = os.path.join(basePath, utPath)

	platformPathMap = {
		'Windows': 'PC',
		'iOS': 'macOS',
		'MacOS': 'macOS',
		'Linux': 'SteamOS',
		'Orbis': 'PS4',
	}
	platformComponent = platformPathMap[platformName] if platformName in platformPathMap else platformName

	# Look for FSLAnalysis folder
	def findAnalysisPath(root: str, requiredComponents):
		normBase = os.path.normpath(basePath)
		candidates = []
		for cur, subdirs, _ in os.walk(root):
			shortCur = os.path.normpath(cur).replace(normBase, '')
			shortCur = shortCur.replace('\\', '/')
			if all([comp in shortCur for comp in requiredComponents]):
				for subdir in subdirs:
					if subdir == 'FSLAnalysis':
						candidates.append(os.path.join(cur, subdir))
		
		if len(candidates) > 0:
			# Handle cases such as a parent directory containing the project name
			# by choosing the path with the most occurences of the required components
			occurenceCount = [sum([candidate.replace('\\', '/').count(comp) for comp in requiredComponents]) for candidate in candidates]
			# For multiple candidates with the same occurences, choose the closest to root
			maxOccurenceCount = max(occurenceCount)
			if occurenceCount.count(maxOccurenceCount) > 1:
				distances = [os.path.normpath(candidate).replace(normBase, '').replace('\\', '/').count('/') for candidate in candidates]
				minDistance = min([9999 if occurenceCount[i] != maxOccurenceCount else distance for i, distance in enumerate(distances)])
				return True, candidates[distances.index(minDistance)]
			else:
				return True, candidates[occurenceCount.index(maxOccurenceCount)]
		return False, root
	
	analysisPathComponents = [f'/{utNameClean}', f'/{conf}', platformComponent]
	if remoteServer:
		analysisPathComponents += '/RemoteServer'
	analysisPathFound, analysisPath = findAnalysisPath(analysisPath, analysisPathComponents)
	while not analysisPathFound and len(analysisPath) >= len(basePath):
		analysisPathFound, analysisPath = findAnalysisPath(os.path.dirname(analysisPath), analysisPathComponents)
	print(f"Analysis path: {analysisPath}")
	if not analysisPathFound:
		# Applications without shaders contain no analysis output
		print("WARNING: No FSL analysis output found!")
	
	# Add analysis for projects that serve as dependencies and contain shaders
	sharedProjects = ['/OS'] # The-Forge on Darwin
	analysisPathsAll = []
	if analysisPathFound:
		analysisPathsAll.append(analysisPath)
	for shared in sharedProjects:
		addPath = analysisPath
		addPathComponents = [shared, f'/{conf}', platformComponent]
		found, addPath = findAnalysisPath(addPath, addPathComponents)
		while not found and len(addPath) >= len(basePath):
			found, addPath = findAnalysisPath(os.path.dirname(addPath), addPathComponents)
		if found:
			print(f"Additional shared analysis path: {addPath}")
			analysisPathsAll.append(addPath)

	# Find all output files
	jsonList = []
	sharedJson = []
	for path in analysisPathsAll:
		for cur, _, files in os.walk(path):
			for file in files:
				if file.endswith('.json'):
					jsonList.append(os.path.join(cur, file))
					if path != analysisPath:
						sharedJson.append(os.path.join(cur, file))

	# Call analysis.py to perform FSL analysis after lowering to an ISA using 
	# offline compilers. On platforms where offline compilers are not used,
	# the analysis is done during shader compilation, the files already contain 
	# the results and analysis.py will exit without doing any additional work.
	print(f"Performing remaining analysis ({conf})")
	with multiprocessing.Pool(processes=multiprocessing.cpu_count()) as pool:
		for jsonPath in jsonList:
			pool.apply_async(invokeAnalysis, (basePath, jsonPath, utName))
		pool.close()
		pool.join()
	print("Analysis complete, comparing to baseline")

	baseline = {}
	if os.path.exists(referenceJson):
		with open(referenceJson, 'r') as file:
			baseline = json.load(file)

	def printResultDiffs(r0, r1):
		for target in r0.keys():
			if target not in r1:
				print(f"\tTarget {target} missing")
		for target in r1.keys():
			if target not in r0:
				print(f"\tNo baseline for target {target}")

		for target, a in r0.items():
			if target in r1:
				b = r1[target]
				if a != b:
					for item_a in a.items():
						key = item_a[0]
						valueBaseline = item_a[1]
						valueAnalysis = b[key]
						if valueBaseline != valueAnalysis:	
							print(f"\t({target}) {key} changed ({valueBaseline} -> {valueAnalysis})")

	# Compare results from analysis and baseline
	print(f"Comparing {len(jsonList)} results to {len(baseline.keys())} in baseline")
	analysisNames = [os.path.basename(path) for path in jsonList]
	baselineChecked = []
	for newName, newPath in zip(analysisNames, jsonList):
		with open(newPath, 'r') as new_file:
			analysis = json.load(new_file)
			
			if newName in baseline:
				baselineChecked.append(newName)
				matchingBaseline = baseline[newName]

				if matchingBaseline != analysis['results']:
					print(f"FAILED {analysis['fsl_filename']}:")
					printResultDiffs(matchingBaseline, analysis['results'])
					result = False
			else:
				if len(analysis['results'].items()) > 0:
					print(f"FAILED {analysis['fsl_filename']}: Missing baseline")
					result = False
	
	if len(baseline.keys()) != len(baselineChecked):
		for base in baseline.keys():
			if base not in baselineChecked:
				print(f'FAILED: No analysis result {base}')
		result = False

	if result:
		print('SUCCESS')

	def writeZip(zipPath, fileList, mode):
		os.makedirs(os.path.dirname(zipPath), exist_ok=True)
		with zipfile.ZipFile(zipPath, mode, compression=zipfile.ZIP_DEFLATED) as outZip:
			for path in fileList:
				if os.path.basename(path) not in outZip.namelist():
					outZip.write(path, os.path.basename(path))

	# Output artifacts
	analysisResult = {}
	# Read and combine all individual analysis JSON files
	for individualJson in jsonList:
		with open(individualJson, 'r') as inFile:
			data = json.load(inFile)
			analysisResult[os.path.basename(individualJson)] = data['results']
	resultPath = os.path.join(basePath, 'Results', 'Analysis', platformName, f'{utName}.json')
	os.makedirs(os.path.dirname(resultPath), exist_ok=True)
	with open(resultPath, 'w') as outFile:
		json.dump(analysisResult, outFile)

	# Raw tool output .txt files to archive in ZIP packages
	zipTxt = os.path.join(basePath, 'Results', 'AnalysisRaw', platformName, f'{utName}.zip')
	zipTxtShared = os.path.join(basePath, 'Results', 'AnalysisRaw', platformName, f'SHARED.zip')

	txtUt = []
	txtShared = []
	for path in analysisPathsAll:
		for cur, _, files in os.walk(path):
			for file in files:
				if file.endswith('.txt'):
					filePath = os.path.join(cur, file)
					if path == analysisPath:
						txtUt.append(filePath)
					else:
						txtShared.append(filePath)
	
	if len(txtUt) > 0:
		writeZip(zipTxt, txtUt, 'w')
	if len(txtShared) > 0:
		writeZip(zipTxtShared, txtShared, 'a')

	buildUrl = os.environ.get('BUILD_URL', 'NotJenkins')
	print(f'\tAfter this platform finishes, these links will be valid:')
	print(f'\tResult: {buildUrl}artifact/Results/Analysis/{platformName}/{utName}.json')
	print(f'\tRaw Analysis Output: {buildUrl}artifact/Results/AnalysisRaw/{platformName}/{utName}.zip')
	print(f'\tRaw Analysis Output (shared shaders): {buildUrl}artifact/Results/AnalysisRaw/{platformName}/SHARED.zip')

	print("-------------------------------------")

	return result

def AddConfigFileArgs(parser):
	global config_file_args
	for argname, macroname in config_file_args:
		parser.add_argument(f'--{argname}', dest=macroname, default=None, action="store_true", help=f'Enables "{macroname}" pre processor define.')
		parser.add_argument(f'--no-{argname}', dest=macroname, action="store_false", help=f'Disables "{macroname}" pre processor define.')

config_file_options = []

def SaveConfigFileArgs(args):
	for _, macroname in config_file_args:
		arg_value = getattr(args, macroname)
		if arg_value != None:
			config_file_options.append((macroname, arg_value))

def FormatTime(timeSeconds):
	return time.strftime("%H:%M:%S", time.gmtime(timeSeconds))

def PrintResults():
	if len(successfulBuilds) > 0:
		print ("Successful Builds list:")
		for build in successfulBuilds:
			print(build['name'], build['conf'], build['platform'], 'in', FormatTime(build['time']))

	print ("")
	if len(failedBuilds) > 0:
		print ("Failed Builds list:")
		for build in failedBuilds:
			print(build['name'], build['conf'], build['platform'], 'in', FormatTime(build['time']))

	if len(successfulTests) > 0:
		print ("Successful tests list:")
		for test in successfulTests:
			if test['gpu'] == "":
				print(test['name'], 'in', FormatTime(test['time']))
			else:
				print(test['name'], test['gpu'], 'in', FormatTime(test['time']))

	print ("")
	if len(failedTests) > 0:
		print ("Failed Tests list:")
		for test in failedTests:
			if test['gpu'] == "":
				print(test['name'], test['reason'], 'in', FormatTime(test['time']))
			else:
				print(test['name'], test['gpu'], test['reason'], 'in', FormatTime(test['time']))

def FindMSBuild17():
	ls_output = ""
	msbuildPath = ""
	try:
		#proc = subprocess.Popen(["C:/Program Files (x86)/Microsoft Visual Studio/Installer/vswhere.exe", "-latest", "-products", "*", "-requires" ,"Microsoft.Component.MSBuild", "-find", "MSBuild\**\Bin\MSBuild.exe"], stdout=subprocess.PIPE,stderr = subprocess.STDOUT, encoding='utf8')

		#open vswhere and parse the output
		proc = subprocess.Popen(["C:/Program Files (x86)/Microsoft Visual Studio/Installer/vswhere.exe", "-version", "[16.0,17.0)", "-requires" ,"Microsoft.Component.MSBuild", "-property", "installationPath"], stdout=subprocess.PIPE,stderr = subprocess.STDOUT, encoding='utf8')

		ls_output = proc.communicate()[0]
		# In case there is more than 1 Visual studio (community, professional, ...) installed on the machine use the first one
		ls_output = ls_output.split('\n')[0]

		#check if vswhere opened correctly
		if proc.returncode != 0:
			print("Could not find vswhere")
		elif ls_output != "":
			msbuildPath = ls_output.strip() + "/MSBuild/Current/Bin/MSBuild.exe"

	except Exception as ex:
		#ERROR
		print(ex)
		print(ls_output)
		print("Could not find vswhere")

	return msbuildPath

#define string is a list of #defines separated by \n.
#Example: #define ACTIVE_TESTING_GPU 1\n#define AUTOMATED_TESTING 1\n
def AddPreprocessorToFile(filePath, defineString, stringToReplace):
	if not os.path.exists(filePath):
		return
	with open(filePath,'r+', newline='') as f:
			lines = f.readlines()
			for i, line in enumerate(lines):
				if line.startswith(stringToReplace) :
					if "#pragma" in stringToReplace:
						lines[i]=line.replace(line,line +defineString)
					else:
						lines[i]=line.replace(line,defineString + "\n" + line)
					break

			f.seek(0)
			for line in lines:
				f.write(line)

def RemovePreprocessorFromFile(filePath, definesList):
	if not os.path.exists(filePath):
		return
	with open(filePath,'r+') as f:
		lines = f.readlines()
		f.seek(0)
		for line in lines:
			writeLine = True

			for define in definesList:
				if define in line:
					writeLine = False
					break

			if writeLine == True:
					f.write(line)

			f.truncate()

# options is a list of (string, bool) pairs
# Example: [('ENABLE_MEMORY_TRACKING', True), ('ENABLE_LOGGING', False)]
def AddConfigOptions(configPath, options):
	if len(options) == 0:
		return
	with open(configPath, 'a') as f:
		for name, enabled in options:
			if enabled:
				f.write(f'\n#ifndef {name}\n#define {name}\n#endif\n')
			else:
				f.write(f'\n#ifdef {name}\n#undef {name}\n#endif\n')

# options is a list of (string, bool) pairs
# Example: [('ENABLE_MEMORY_TRACKING', True), ('ENABLE_LOGGING', False)]
def RemoveConfigOptions(configPath, options):
	# exit if options is empty
	if not options:
		return
	with open(configPath, 'r+') as f:
		lines = f.readlines()
		# Remove options from the end of the file, so that file can act like a stack
		for i in reversed(range(len(lines))):
			line = ' ' + lines[i]
			remove_opt = None
			for j,(opt, _) in enumerate(options):
				# Check for the exact match of the option
				# For example without newline and space
				# option ENABLE_AB would be triggered by option ENABLE_A
				opt = f" {opt}\n"

				if opt in line:
					# Format:
					#[i-2]:.*\n
					#[i-1]:#ifn?def {name}\n
					#[i  ]:#(define|undef) {name}\n
					#[i+1]:#endif\n
					lines[i-2] = lines[i-2][:-1]
					lines[i-1] = ''
					lines[i] = ''
					lines[i+1] = ''
					remove_opt = j
					break

			if remove_opt != None:
				options.pop(remove_opt)
				if not options:
					break

		f.seek(0)
		for line in lines:
			f.write(line)
		f.truncate()


def AddTestingPreProcessor(enabledGpuSelection, enabledBrowserStackTesting):
	if not ShouldRunStep("AddTestingPreProcessor"):
		return

	if setDefines == True:
		print("Adding Automated testing preprocessor defines", file = sys.stderr)
		macro = "#define AUTOMATED_TESTING 1"
		if enabledGpuSelection:
			macro += "\n#define ACTIVE_TESTING_GPU 1"
		if enabledBrowserStackTesting:
			macro += "\n#define BROWSERSTACK_TESTING 1"
		AddPreprocessorToFile("Common_3/Application/Config.h", macro + "\n", "#pragma")

	if config_file_options:
		print('Adding config options preprocessor defines', file = sys.stderr)
		AddConfigOptions("Common_3/Application/Config.h", config_file_options)


def RemoveTestingPreProcessor():
	if not ShouldRunStep("RemoveTestingPreProcessor"):
		return

	testingDefines = ["#define AUTOMATED_TESTING", "#define ACTIVE_TESTING_GPU", "#define BROWSERSTACK_TESTING"]
	memTrackingDefines = ["#define USE_MEMORY_TRACKING"]
	if setDefines == True:
		print("Removing automated testing preprocessor defines", file = sys.stderr)
		RemovePreprocessorFromFile("Common_3/Application/Config.h", testingDefines)

	if config_file_options:
		print('Removing config options preprocessor defines', file = sys.stderr)
		RemoveConfigOptions("Common_3/Application/Config.h", config_file_options)

def ExecuteTimedCommand(cmdList, printStdout: bool):
	try:
		if isinstance(cmdList, list):
			print("Executing Timed command: " + ' '.join(cmdList), file = sys.stderr)
		else:
			print("Executing Timed command: " + cmdList, file = sys.stderr)

		captureOutput = (printStdout == False)

		#10 minutes timeout
		proc = subprocess.run(cmdList, capture_output=captureOutput, timeout=maxIdleTime)

		return (proc.returncode, proc.stderr, proc.stdout)
	except subprocess.TimeoutExpired as timeout:
		print(timeout, file = sys.stderr)
		print("App hanged and was forcibly closed.", file = sys.stderr)
		return (-1, "Command killed due to Timeout".encode(encoding='utf8'), "".encode(encoding='utf8')) # error return code
	except Exception as ex:
		print("-------------------------------------", file = sys.stderr)
		if isinstance(cmdList, list):
			print("Failed Executing Timed command: " + ' '.join(cmdList), file = sys.stderr)
		else:
			print("Failed Executing Timed command: " + cmdList, file = sys.stderr)
		print(ex, file = sys.stderr)
		print("-------------------------------------", file = sys.stderr)
		return (-1, f"{ex}".encode(encoding='utf8'), "".encode(encoding='utf8')) # error return code

def ExecuteCommandWOutput(cmdList, printException = True):
	try:
		print("", file = sys.stderr)
		print("Executing command: " + ' '.join(cmdList), file = sys.stderr)
		print("", file = sys.stderr)
		ls_lines = subprocess.check_output(cmdList).splitlines()
		return ls_lines
	except Exception as ex:
		if printException == True:
			print("-------------------------------------", file = sys.stderr)
			print("Failed executing command: " + ' '.join(cmdList), file = sys.stderr)
			print(ex, file = sys.stderr)
			print("-------------------------------------", file = sys.stderr)
		return ""  #return error

	return ""

def XBoxCommand(cmdList, verbose=True):
	if arguments.fslanalysisonly:
		return ["Game unknown running", "successfully"]
	
	if verbose:
		print("Executing command: " + ' '.join(cmdList), file = sys.stderr)
	try:
		ls_lines = subprocess.check_output(cmdList).splitlines()
		return [ line.decode('utf-8') for line in ls_lines]
	except Exception as ex:
		print("-------------------------------------", file = sys.stderr)
		print("Failed Executing command: " + ' '.join(cmdList), file = sys.stderr)
		print(ex, file = sys.stderr)
		print("-------------------------------------", file = sys.stderr)
		return [""]

def ExecuteCommand(cmdList,outStream):
	try:
		print("", file = sys.stderr)
		if isinstance(cmdList, list):
			print("Executing command: " + ' '.join(cmdList), file = sys.stderr)
		else:
			print("Executing command: " + cmdList, file = sys.stderr)
		print("", file = sys.stderr)
		proc = subprocess.Popen(cmdList, stdout=outStream)
		proc.wait()

		return (proc.returncode, proc.stderr, proc.stdout)
	except Exception as ex:
		print("-------------------------------------", file = sys.stderr)
		if isinstance(cmdList, list):
			print("Failed Executing command: " + ' '.join(cmdList), file = sys.stderr)
		else:
			print("Failed Executing command: " + cmdList, file = sys.stderr)
		print(ex, file = sys.stderr)
		print("-------------------------------------", file = sys.stderr)
		return (-1, f"{ex}".encode(encoding='utf8'), "".encode(encoding='utf8')) # error return code

def SilentExecuteCommand(cmdList):
	try:
		print("", file = sys.stderr)
		if isinstance(cmdList, list):
			print("Executing command with no output: " + ' '.join(cmdList), file = sys.stderr)
		else:
			print("Executing command with no output: " + cmdList, file = sys.stderr)
		print("", file = sys.stderr)
		proc = subprocess.Popen(cmdList, stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
		proc.wait()

		return (proc.returncode, proc.stderr, proc.stdout)
	except Exception as ex:
		print("-------------------------------------", file = sys.stderr)
		if isinstance(cmdList, list):
			print("Failed Executing command: " + ' '.join(cmdList), file = sys.stderr)
		else:
			print("Failed Executing command: " + cmdList, file = sys.stderr)
		print(ex, file = sys.stderr)
		print("-------------------------------------", file = sys.stderr)
		return (-1, f"{ex}".encode(encoding='utf8'), "".encode(encoding='utf8')) # error return code

def ExecuteCommandErrorOnly(cmdList):
	try:
		print("", file = sys.stderr)
		print("Executing command: " + ' '.join(cmdList), file = sys.stderr)
		print("", file = sys.stderr)
		DEVNULL = open(os.devnull, 'w')
		proc = subprocess.Popen(cmdList, stdout=DEVNULL, stderr=subprocess.STDOUT)
		proc.wait()

		if proc.returncode != 0:
			return proc.returncode
	except Exception as ex:
		print("-------------------------------------", file = sys.stderr)
		print("Failed executing command: " + ' '.join(cmdList), file = sys.stderr)
		print(ex, file = sys.stderr)
		print("-------------------------------------", file = sys.stderr)
		return -1  #error return code

	return 0 #success error code

def CheckTest(test, fileName, gpuLine, check_ub_error, is_iOS, elapsedTime):
	returnCode = test[0]
	stdStreams = (test[1], test[2])

	# Sanitizer errors on iOS crash the program but don't output the error.
	# This checks that a runtime error is due to a sanitzer error and manually
	# outputs the sanitizer error type and call stack.
	if is_iOS and returnCode != 0:
		if stdStreams[0] != None:
			out = stdStreams[0].decode('utf-8')
			unsupported_test = re.search(r"Application unsupported", out)
			if unsupported_test:
				print("---Ignoring failure due to unsupported application ---")
				returnCode = 0
		if stdStreams[1] != None:
			out = stdStreams[1].decode('utf-8')
			sanitizer_type = re.search(r"(AddressSanitizer|UndefinedBehavior)", out)
			if sanitizer_type: # error due to sanitizer
				stop_reason = re.search(r"stop reason = .*", out)
				call_stack = re.findall(r"frame #\d+: 0x\w+ .*", out)
				print(sanitizer_type.group(0) + " Error")
				print(stop_reason.group(0))
				count = 0
				for stack_frame in call_stack:
					if "frame #" + str(count) in stack_frame:
						print("\t" + stack_frame)
						count += 1
	# UB errors on macOS and Switch only output a runtime error message, but test still passes.
	# This forces it to fail.
	elif returnCode == 0 and check_ub_error:
		sanitizer_error_pattern = re.compile(r"(\s.* runtime error: .*\s)")
		for stdStream in stdStreams:
			if stdStream == None:
				continue
			match = sanitizer_error_pattern.search(stdStream.decode('utf-8'))
			if match:
				err = match.group(1)
				print("===============")
				print("SANITIZER ERROR")
				print(err.strip())
				print("===============")
				returnCode = -1
				break

	if returnCode != 0:
		print("FAILED TESTING ", fileName)
		print("Return code: ", returnCode)
		failedTests.append({'name':fileName, 'gpu':gpuLine, 'reason':'Runtime Failure', 'time':elapsedTime})
	else:
		successfulTests.append({'name':fileName, 'gpu':gpuLine, 'time':elapsedTime})

	return returnCode

def ExecuteBuild(cmdList, fileName, configuration, platform):
	startTime = time.time()
	returnCode = ExecuteCommand(cmdList, sys.stdout)[0]
	elapsedTime = time.time() - startTime

	if returnCode != 0:
		print("FAILED BUILDING ", fileName, configuration)
		failedBuilds.append({'name':fileName,'conf':configuration, 'platform':platform, 'time':elapsedTime})
	else:
		successfulBuilds.append({'name':fileName,'conf':configuration, 'platform':platform, 'time':elapsedTime})

	return returnCode

def ExecuteTest(cmdList, fileName, regularCommand, gpuLine = "", printStdout: bool = False, check_ub_error = False, is_iOS = False):
	returnCode = 0

	if arguments.fslanalysisonly:
		return 0

	startTime = time.time()

	if regularCommand:
		cmdResult = ExecuteCommand(cmdList, None)
		elapsedTime = time.time() - startTime
		returnCode = CheckTest(cmdResult, fileName, gpuLine, check_ub_error, is_iOS, elapsedTime)
	else:
		cmdResult = ExecuteTimedCommand(cmdList, printStdout)
		elapsedTime = time.time() - startTime
		returnCode = CheckTest(cmdResult, fileName, gpuLine, check_ub_error, is_iOS, elapsedTime)

	if returnCode == 0:
		print("Success", file=sys.stderr)
	else:
		print("Failure, error: failed Testing the project with non-zero status code", file=sys.stderr)

	return returnCode

def GetBundleIDFromIOSApp(filename):
	try:
		#need to parse xml configuration to get every project
		import json
		filename = filename + "/Info.plist"
		if not os.path.exists(filename):
			return ""

		fileContents = ExecuteCommandWOutput(["plutil", "-convert", "json", "-o", "-", "--",filename])
		fileContents = (b"".join(fileContents)).decode('utf-8')

		if fileContents == "":
			return fileContents
		plistJson = json.loads(fileContents)
		return plistJson["CFBundleIdentifier"]
	except Exception as ex:
		print("Failed retrieving plist file")
		print(ex)
		return ""

#Get list of folders in given root with the given name
#xan specific depth to look only under a limited amount of child dirs
#default depth value is -1 --> no limit on depth
def FindFolderPathByName(rootToSearch, name, depth = -1):
	folderPathList = []
	finalPath = rootToSearch
	# traverse root directory, and list directories as dirs and files as files
	for root, dirs, files in os.walk(finalPath):
		for dirName in fnmatch.filter(dirs, name):
			folderPathList.append(os.path.join(os.path.join(root,dirName)) + os.path.sep)
		if depth == 0:
			break
		depth = depth - 1
	return folderPathList

def GetFilesPathByExtension(rootToSearch, extension, wantDirectory, maxDepth=-1):
	filesPathList = []
	finalPath = rootToSearch
	# traverse root directory, and list directories as dirs and files as files
	for root, dirs, files in os.walk(finalPath):
		if wantDirectory:
			#Need to test that
			#for dirName in fnmatch.filter(dirs, "*."+extension):
			#	filesPathList.append(os.path.join(root,dirName)

			#in mac os the xcodeproj are not files but packages so they act as directories
			path = root.split(os.sep)
			#separating the root to get extentions will give us ['path_here'/01_Transformations, xcodeproj]
			pathLast =  path[-1]
			if pathLast:
				pathLastExt = pathLast.split(os.extsep)[-1]
				if pathLastExt == extension:
					filesPathList.append(root)
		else:
			for filename in fnmatch.filter(files, "*." + extension):
				filesPathList.append(os.path.join(root, filename))

		if maxDepth == 0:
			break
		maxDepth = maxDepth - 1

	return filesPathList

def GetMemLeakFile(exeFilePath):
	print (exeFilePath)
	exeFileWithoutExt = exeFilePath.split('.')[0]
	memLeakFile = exeFileWithoutExt + ".memleaks"
	return memLeakFile

def GetLogFile(exeFilePath):
	exeFileWithoutExt = exeFilePath.split('.')[0]
	logFile = exeFileWithoutExt + ".log"
	return logFile

LOG_HEADER_SIZE = 73
TIMESTAMP_SIZE = 19
TIMESTAMP_FORMAT = "%Y-%m-%d %H:%M:%S"
# Used for some platforms that reads directly from stdout
def checkLogStr(str, startTime, hasHeader):
    timestampStart = 0
    if hasHeader:
        timestampStart = LOG_HEADER_SIZE
    timestampStr = str[timestampStart:timestampStart + TIMESTAMP_SIZE]

    try: 
        logTime = time.mktime(time.strptime(timestampStr, TIMESTAMP_FORMAT))
    except Exception as e:
        print(f"Failed to extract timestamp: {e}, timestamp str: {timestampStr}, expected format: {TIMESTAMP_FORMAT}")
        return False

    return logTime > startTime

def tryReadLog(logFilePath):
	try:
		if os.path.exists(logFilePath):
			with open(logFilePath) as f:
				return f.read()
	except TypeError:
		print("Failed to read log file: " + logFilePath)
	return ""

"""
projRootFolder should be one of those:
	-Unit_Tests
	-Aura
	-VisibilityBuffer
This function will mark the first available gpu config as used (this should be called after a run)
It returns false if there are no gpu's left to test, true otherwise
If No GPu's are left then it will recover the file
"""

activeGpusConfiguration = """#
#<vendor_id>, <model_id>,<preset>,<device_name>, <revision_id>
0x10de; 0x1b80; Ultra; Nvidia Geforce GTX 1080; 0xa1
0x10de; 0x1402; Medium; Nvidia Geforce GTX 950; 0xa1
0x1002; 0x67df; High; Radeon (TM) RX 480 Graphics; 0xc7
0x1002; 0x687f; High; Radeon RX Vega; 0xc3
0x1002; 0x699f; Medium; Radeon RX550/550 Series; 0xc7
0x8086; 0x5912; Low; Intel(R) HD Graphics 630; 0x4
"""
originalActiveGpuConfigLines = []
def selectActiveGpuConfig(forgeDir, projRootFolder, projectName, runIndex):
	global activeGpusConfiguration
	global originalActiveGpuConfigLines
	#remove file extension from project name
	#print(projectName)
	projectName = os.path.splitext(projectName)[0]

	#need to have
	if "Unit_Tests" in projRootFolder:
		filename = "/Examples_3/"+projRootFolder+"/src/"+projectName+"/GPUCfg/activeTestingGpu.cfg"
	elif "Ephemeris" in projectName:
		filename = "/../Custom-Middleware/Examples_3/Ephemeris/src/GPUCfg/activeTestingGpu.cfg"
	elif "Aura" in projRootFolder:
		filename = "/../Custom-Middleware/Examples_3/Aura/src/GPUCfg/activeTestingGpu.cfg"
	elif "RTGI" in projRootFolder:
		filename = "/../Custom-Middleware/Examples_3/RTGI/src/GPUCfg/activeTestingGpu.cfg"
	elif "PixelPuzzle_2" in projRootFolder:
		filename = "/../Custom-Middleware/Examples_3/PixelPuzzle_2/src/GPUCfg/activeTestingGpu.cfg"
	elif "NRC" in projRootFolder:
		filename = "/../Custom-Middleware/Examples_3/NRC/src/GPUCfg/activeTestingGpu.cfg"
	else:
		filename = "/Examples_3/"+projRootFolder+"/src/GPUCfg/activeTestingGpu.cfg"

	filename = filename.replace("/",os.path.sep)

	filename = forgeDir + filename

	#create active gpu config if it doesn't exist
	#this is only valid for our internal testing rig
	#this way we can commit activeTestGpu files
	if not os.path.exists(filename):
		#check if GPUCfg folder exists, if not create it.
		dirName = os.path.dirname(filename)
		if not os.path.exists(dirName):
			os.makedirs(dirName)
		f = open(filename, "w+")
		f.write(activeGpusConfiguration)

	removedMatch = False
	foundMatch = False
	lineMatch = ""
	with open(filename,'r+') as f:
		lines = f.readlines()
		if runIndex == 0:
			originalActiveGpuConfigLines = []
			for i,line in enumerate(lines):
				originalActiveGpuConfigLines.append(line)
				if not line.startswith('#'):
					return {'running':True, 'lineMatch': line}

		for i, line in enumerate(lines):
			if not line.strip():
				continue
			if not line.startswith('#') and not removedMatch:
				lines[i]=line.replace(line,"# " +line)
				removedMatch = True
				continue
			if removedMatch and not line.startswith('#'):
				print("Found line", line)
				lineMatch = line
				foundMatch = True
				break

		if foundMatch:
			f.seek(0)
			for line in lines:
				f.write(line)
		else:
			f.seek(0)
			f.truncate()
			for line in originalActiveGpuConfigLines:
				f.write(line)

	#if we are done then we can remove the file
	if not foundMatch and os.path.exists(filename):
		try:
			os.remove(filename)
		except OSError as e:  ## if failed, report it back to the user ##
			print(("Error: %s - %s." % (e.filename, e.strerror)))



	return {'running':foundMatch, 'lineMatch': lineMatch}

RET_CODE_NORMAL                 = 0x00
RET_CODE_CRITICAL_ERROR         = 0xFF
RET_CODE_WARNING                = 0x02

RET_CODE_SCREENSHOT_TEST_FAILED = RET_CODE_WARNING

def GetBrowserStackFilePhoneCount(deviceTypeName, phoneListFile):
	# get the number of phones to test
	phoneCount = 0
	if os.path.exists(phoneListFile):
		with open(phoneListFile, 'rt') as f:
			doAdd = False
			for line in f.readlines():
				cnt = len(line)
				if cnt == 0:
					continue
				if cnt >= 3 and line[0] == '#' and line[1] == '#' and line[2] == '#':
					break
				cnt = len(line)
				if line[0] == '#':
					continue

				line_lower = line.lower()

				if cnt >= 3 and line[2] == '-':
					ind = line_lower.find(deviceTypeName)
					doAdd = ind != -1

				if doAdd:
					phoneCount = phoneCount + 1
			f.close()
	return phoneCount

def MakeBrowserStackYaml(deviceTypeName, ext, testName, phoneListFile):

	user = os.getenv('BROWSERSTACK_USER')
	key = os.getenv('BROWSERSTACK_KEY')

	bstackYaml = (
		f'userName: {user}\n'
		f'accessKey: {key}\n'
		'framework: python\n'
		'idleTimeout: 120\n'
		'platforms:\n'
	)

	phonesAdded = 0

	if arguments.bsparams:
		phones = arguments.phonelist
		evalDetailPos = -1
		for element in phones:
			if element == deviceTypeName:
				if phonesAdded >= BROWSERSTACK_MAX_CONCURRENT_PHONES:
					break
				bstackYaml = bstackYaml + f"  - platformName: {element}\n"
				evalDetailPos = 0
				phonesAdded = phonesAdded + 1
			elif evalDetailPos == 0:
				nameWithSpaces = element.replace("_", " ")
				bstackYaml = bstackYaml + f"    deviceName: {nameWithSpaces}\n"
				evalDetailPos = 1
			elif evalDetailPos == 1:
				bstackYaml = bstackYaml + f"    platformVersion: {element}\n"
				evalDetailPos = 2
			else:
				print("Error! Extraneous details found in param input.")
				# technically allows feeding in new features quickly, but shouldn't currently be needed
				bstackYaml = bstackYaml + f"    {element}\n"
	else:
		# get the scripted list to test
		with open(phoneListFile, 'rt') as f:
			doAdd = False
			for line in f.readlines():
				cnt = len(line)
				if cnt == 0:
					continue
				if cnt >= 3 and line[0] == '#' and line[1] == '#' and line[2] == '#':
					break
				cnt = len(line)
				if line[0] == '#':
					continue

				line_lower = line.lower()

				if cnt >= 3 and line[2] == '-':
					ind = line_lower.find(deviceTypeName)
					doAdd = ind != -1
					if doAdd:
						phonesAdded = phonesAdded + 1
						if phonesAdded > BROWSERSTACK_MAX_CONCURRENT_PHONES:
							break

				if doAdd:
					if line_lower.find("platformname") != -1 or line_lower.find("devicename") != -1 or line_lower.find("platformversion") != -1:
						bstackYaml = bstackYaml + line

			f.close()

	testLower = str(testName).lower()

	bstackYaml = bstackYaml + (
		'browserstackLocal: true\n'
		f'buildName: {testLower}-{arguments.bstriggertype}-Build\n'
		f'projectName: {testName}\n'
		f'app: {testName}.{ext}\n'
	)

	return bstackYaml, phonesAdded

def GetGPUNameFromLog(logStr):
	for line in logStr.splitlines():
		substr = "Name of selected gpu: "
		strInd = line.find(substr)
		if strInd != -1:
			gpuStrStart = strInd + len(substr)
			return line[gpuStrStart:]
	return "<gpu name not found>"

def GetAppUnsupportedFromLog(logStr):
	for line in logStr.splitlines():
		if "Application unsupported" in line:
			return True
		if "does not work on this device" in line:
			return True
	return False

def CreateIpaFromApp(testName, path):
	appPath = os.path.join(path, f'{testName}.app')
	ipaPath = os.path.join(path, f'{testName}.ipa')
	with zipfile.ZipFile(ipaPath, 'w', compression=zipfile.ZIP_DEFLATED) as outZip:
		for root, dirs, files in os.walk(appPath):
			for file in files:
				filePath = os.path.join(root, file)
				outZip.write(filePath, os.path.join('Payload', f'{testName}.app', os.path.relpath(filePath, appPath)))

def TestIOSBrowserstack(bStackIosPythonFile, basePath, binBuildPath, projName, config, memleakFile, logFile, phoneListFile, testArgs=[]):
	CreateIpaFromApp(projName, binBuildPath)

	bstackYaml, phoneCount = MakeBrowserStackYaml("ios", "ipa", projName, phoneListFile)

	if phoneCount <= 0:
		print("No iOS phones provided to perform testing on Browserstack, skipping test step.")
		return

	os.chdir(binBuildPath)

	# output the file browserstack uses to moderate tests
	with open('browserstack.yml','wt') as f:
		f.write(bstackYaml)

	with open('ios_test.args', 'wt') as f:
			writeStr = ''
			for arg in testArgs:
				writeStr += str(arg)
				writeStr += ','
			f.write(writeStr[:-1])

	os.environ['BS_TRIGGER_TYPE'] = arguments.bstriggertype

	startTime = time.time()

	print("Running BrowserStack test:")
	browserStackCommand = [ "browserstack-sdk", "python", bStackIosPythonFile ]
	# try running via a few different methods to see why things aren't working as expected
	retVal = ExecuteCommand(browserStackCommand, sys.stdout)

	if retVal[0] == -1:
		browserStackCommand[0] = "/opt/homebrew/bin/browserstack-sdk"
		retVal = ExecuteCommand(browserStackCommand, sys.stdout)

	if retVal[0] == -1:
		browserStackCommand = [ "sh", "browserstack-sdk", "python", bStackIosPythonFile ]
		retVal = ExecuteCommand(browserStackCommand, sys.stdout)

	if retVal[0] == -1:
		checkCmd = [ "ls", "/opt/homebrew/bin/" ]
		ExecuteCommand(browserStackCommand, sys.stdout)

	elapsedTime = time.time() - startTime
	checkTestResult = CheckTest(retVal, projName, "BrowserStack iOS", False, False, elapsedTime)

	if retVal[0] == -1:
		# Browserstack failed to run across the board, no need to try screenshot testing
		print("None of the BrowserStack calls worked!")
		return (-1, False, False)

	error = False
	warning = False
	errLeak = False
	numUnsupported = 0
	numFailed = 0

	print("")
	print("Showing results for tests in: " + os.getcwd())
	print("")

	# test results
	numDirsExpected = bstackYaml.count("- platformName")
	dirs = FindFolderPathByName("./", "bs_res_*")
	numFound = len(dirs)

	if numFound < numDirsExpected:
		print(f"A test dir is missing! Only {numFound} out of {numDirsExpected} found, those being: {dirs}")
		error = True

	cwdList = os.getcwd().split(os.sep)

	for dir in dirs:
		trimmedDir = dir.strip('./').split(os.sep)
		absDir = os.sep.join(cwdList + trimmedDir)
		os.chdir(absDir)

		phoneDirName = trimmedDir[0]
		phoneName = phoneDirName.removeprefix("bs_res_").replace('_', ' ')
		print(f'--- {phoneName} ---')
		logStr = tryReadLog("files/" + logFile)
		print(logStr)
		gpuName = "<gpu unknown>"
		isUnsupported = False
		if logStr:
			gpuName = GetGPUNameFromLog(logStr)
			isUnsupported = GetAppUnsupportedFromLog(logStr)
		leaksDetected = FindMemoryLeaks("files/" + memleakFile)
		if leaksDetected:
			errLeak = True

		statusFiles = GetFilesPathByExtension("./", "status", False)
		testFailed = False
		for statusFile in statusFiles:
			if (projName in statusFile):
				with open(statusFile) as sFile:
					bsStatus = sFile.read().lower()
					print("Browserstack test execution status: ", bsStatus)
					if "warning" in bsStatus:
						warning = True
					elif "error" in bsStatus:
						testFailed = True
						numFailed += 1
		
		if testFailed and checkTestResult == 0:
			failedTests.append({ "reason" : "Browserstack test failed.", **successfulTests.pop()})

		if (leaksDetected == True or isUnsupported):
			reason = ""
			if isUnsupported:
				reason += "App Unsupported"
				numUnsupported += 1
			if leaksDetected == True:
				reason += ", Memory Leaks"
			if testFailed:
				reason += ", Browserstack Test failed"

			failedTests.append({'name': "[browserstack] " + phoneName, 'gpu': gpuName, 'reason': reason, 'time': elapsedTime / len(dirs)})

		print()
		print('==============================================')
		print()

	os.chdir(binBuildPath)

	print('**********************************************')
	print()
	return (RET_CODE_CRITICAL_ERROR if error else (RET_CODE_WARNING if warning else RET_CODE_NORMAL), errLeak, numUnsupported, numFailed)

def TestXcodeProjects(iosTesting, macOSTesting, browserstackTesting, iosDeviceId, benchmarkFrames, sanitizer_pass):
	errorOccured = False
	shouldWarn = False

	projects = GetFilesPathByExtension("./Examples_3/","app", True)
	# Add Aura, Ephemeris, and RTGI
	projects.extend(GetFilesPathByExtension("../Custom-Middleware/Examples_3/","app", True))
	# Remote editor
	projects.extend(GetFilesPathByExtension("../Remote-Editor/","app", False));
	iosApps = []
	osxApps = []
	appsToTest = []

	config = "Debug" if (sanitizer_pass or arguments.rundebug)  else "Release"

	#macOS versions that are currently being tested in Jenkins Pipelines
	macOS_test_versions = ["11.7.10", "15.5"]

	disable_shader_validation_for_projects = dict()
	# Need to disable shader validation for tests that use ICBs
	# ICBs don't support shader validation.
	for test_version in macOS_test_versions:		
		disable_shader_validation_for_projects[test_version] = [
			'Aura',
			'Visibility_Buffer',
			'Visibility_Buffer2',
			'09_LightShadowPlayground',
			'09a_HybridRaytracing',
			'10_ScreenSpaceReflections',
			'15a_VisibilityBufferOIT',
			'39_ParticleSystem',
			'RTGI',
		]

	#version specific disables
	disable_shader_validation_for_projects["11.7.10"].extend(["03_MultiThread", "Ephemeris"])

	for proj in projects:
		if config in proj or 'BinSanitizers' in proj:
			#skip asset  pipeline tool during sanitizer
			if sanitizer_pass and ("AssetPipeline" in proj or 'BinSanitizers' not in proj):
				continue
			if not sanitizer_pass and 'BinSanitizers' in proj:
				continue
			#we don't want to build Xbox one solutions when building PC
			if "_iOS" in proj:
				iosApps.append(proj)
			else :
				osxApps.append(proj)

	#if specific ios id was passed then run for that device
	#otherwise run on first device available
	if iosTesting:
		appsToTest = iosApps
		if not browserstackTesting and not iosDeviceId or iosDeviceId == '-1':
			lines = subprocess.check_output(['ios-deploy', '--detect', '--timeout', '1']).decode().splitlines()
			for line in lines[1:]:
				if 'WIFI' not in line:
					iosDeviceId = line.strip().split(' ')[2]
					break
			else:
				msg = "\n".join(lines)
				raise RuntimeError(f'Failed to find suitable iOS device from output: \n{msg}')

	if macOSTesting:
		appsToTest.extend(osxApps)

	# Delete old crash report files
	crashReportRoot = os.path.join(str(Path.home()), 'Library/Logs/DiagnosticReports')
	if os.path.exists(crashReportRoot):
		for reportFilename in os.listdir(crashReportRoot):
			fullPath = os.path.join(crashReportRoot, reportFilename)
			try:
				if os.path.isfile(fullPath) or os.path.islink(fullPath):
					os.unlink(fullPath)
				elif os.path.isdir(fullPath):
					shutil.rmtree(fullPath)
			except Exception as e:
				print(f"Failed to delete {fullPath} due to {e.message}")

	currDir = os.getcwd()
	browserStackFolder = currDir + os.sep + 'Jenkins' + os.sep + "BrowserStack" + os.sep
	bStackIosPythonPath = browserStackFolder + 'PyBrowserstackIOS.py'
	phoneListFile = browserStackFolder + 'test_list.txt'

	for app in appsToTest:
		app = str(Path(app).absolute())
		startTime = time.time() - 1.0 # Account for percision error.
		logCheckPassed = True
		leaksDetected = False
		screenshotTestingPassed = True
		fslAnalysisTestingPassed = True
		#get working directory (excluding the xcodeproj in path)
		rootPath = os.sep.join(app.split(os.sep)[0:-1])
		filename = app.split(os.sep)[-1].split(os.extsep)[0]
		if not ShouldRunStep(filename):
			continue

		#save current work dir
		currDir = os.getcwd()
		#change dir to xcodeproj location
		os.chdir(rootPath)
		command = []
		retCode = -1
		is_iOS = True if "_iOS" in filename else False
		xcode_device = "ios" if "_iOS" in filename else "macos"
		# get the memory leak file path
		memleakFile = GetMemLeakFile(filename.split("_iOS")[0])
		logFile = GetLogFile(filename.split("_iOS")[0])

		utPath = rootPath

		iosArgs = []
		if benchmarkFrames > 0:
			iosArgs += ['-b', str(benchmarkFrames)]

		if is_iOS:
			has_device_id = not iosDeviceId == "-1" and not iosDeviceId == ""
			bundleID = GetBundleIDFromIOSApp(filename + ".app")

			if browserstackTesting:
				retCode, leaksDetected, numUnsupported, numFailed = TestIOSBrowserstack(bStackIosPythonPath, currDir, rootPath, filename, config, memleakFile, logFile, phoneListFile, iosArgs)
				
				if retCode != RET_CODE_CRITICAL_ERROR:
					if leaksDetected:
						errorOccured = True
					if numUnsupported:
						errorOccured = True
					if numFailed:
						errorOccured = True

				if retCode == RET_CODE_WARNING:
					shouldWarn = True
				elif retCode == RET_CODE_CRITICAL_ERROR:
					errorOccured = True

			else:
				global USING_APPIUM
				if "36_AlgorithmsAndContainers" in app:
					USING_APPIUM = False #Since UT36 isn't a full windowed app and exists quickly, running through appium causes an appium exception.

				if USING_APPIUM:
					# In Python imports are cached so this will only actually import once
					from appium import webdriver

					from appium.options.common.base import AppiumOptions
					caps = {
						'automationName': 'XCUITest',
						'platformName': 'iOS',
						"udid": iosDeviceId,
						"bundleId": bundleID,
						'app': str(Path(app).absolute()),
						'processArguments': json.dumps({
						'args': iosArgs,
						# force Metal validation layer for iOS
						'env': {'METAL_DEVICE_WRAPPER_TYPE': '1'}
            		})
					}
					ops = AppiumOptions()
					ops.load_capabilities(caps)
					driver = None
					returnCode = 0
					try:
						driver = webdriver.Remote('http://localhost:4723', options=ops)
					except Exception as e:
						print(f"iOS Appium test exception: {e}")
						returnCode = 1
					finally:
						now = time.time()
						end = now + maxIdleTime
						if driver != None:
							while driver.query_app_state(bundleID) >= 2 and time.time() < end:
								time.sleep(0.1)
							if driver.query_app_state(bundleID) >= 2:
								driver.quit()

						retCode = returnCode
				else:
					has_device_id = not iosDeviceId == "-1" and not iosDeviceId == ""

					#if specific ios id was passed then run for that device
					#otherwise run on first device available
					#print iosDeviceId
					command = ["ios-deploy","--uninstall","-b",filename + ".app","-I", "-v"]
					if has_device_id:
						command.append("--id")
						command.append(iosDeviceId)

					#run with benchmarking mode if specified
					if benchmarkFrames > 0:
						command.append("-a")
						command.append("-b")
						command.append(str(benchmarkFrames))

					# enable Metal validation layer on iOS
					command += ["-s", "MTL_SHADER_VALIDATION=1"]
					command += ["-s", "MTL_DEBUG_LAYER=1"]

					retCode = ExecuteTest(command, filename, False,printStdout=True, is_iOS=True)
					now = time.time()

				if bundleID != "":
					if os.path.exists("./Library"):
						shutil.rmtree("./Library")

					# Downloads log and prints it
					logDownloadCommand = ["ios-deploy","--bundle_id",bundleID,"--download=/Documents","--to","./"]

					utPath = os.path.join(utPath, "Documents")

					if has_device_id:
						logDownloadCommand.append("--id")
						logDownloadCommand.append(iosDeviceId)

					logDownloaded = ExecuteCommand(logDownloadCommand, sys.stdout)[0]
					if logDownloaded == 0:
						iosLogFile = "Documents/" + logFile
						logStr = tryReadLog(iosLogFile)
						if logStr:
							print(logStr)
							logCheckPassed = checkLogStr(logStr, startTime, True)
							retCode = CheckTest( (retCode, logStr.encode('utf-8'), b''), app, gpuLine='', check_ub_error=False, is_iOS=True, elapsedTime=time.time() - now)
					else:
						print("[Error] Log file could not be downloaded for:" + bundleID)

					if retCode == 0:
						leaksDetected = FindMemoryLeaks("Documents/"+ memleakFile)
						if benchmarkFrames > 0:
							benchmarkData = RecordBenchmarkFilePath("IOS", filename.split(".")[0].split("_iOS")[0], "Documents/")
							print(benchmarkData)

					#uninstall bundle if bundle id was found
					command = ["ios-deploy","--uninstall_only","--bundle_id",bundleID]
					ExecuteCommand(command, sys.stdout)
				else:
					print("[Error] Bundle ID NOT found:" + bundleID)

		else:
			command = ["./" + filename + ".app/Contents/MacOS/" + filename]
			#run with benchmarking mode if specified
			if benchmarkFrames > 0:
				command.append("-b")
				command.append(str(benchmarkFrames))

			#Always force shader recompilation at the time of PSO creation
			os.environ['MTL_SHADER_CACHE_SIZE'] = '0'

			#Always enable API validation
			os.environ['MTL_DEBUG_LAYER'] = '1'

			os.environ['SYSTEM_VERSION_COMPAT'] = '0'
			os_version_str = subprocess.check_output("sw_vers").decode()
			os_version = str(os_version_str.splitlines()[1].split(':')[1]).replace('\t', '')
			if not "11.7.10" in os_version:
				#Bug in Metal on macOS 11.7.10 which causes a crash if we set this environment variable.
				# Default behavior is to assert so explicitly setting this is not required. 
				os.environ['MTL_DEBUG_LAYER_ERROR_MODE'] = 'assert'

			os.environ['MTL_DEBUG_LAYER_VALIDATE_STORE_ACTIONS'] = '1'

			# Don't enable shader validation for certain UTs that have issues
			if filename not in disable_shader_validation_for_projects.get(os_version, []):
				os.environ['MTL_SHADER_VALIDATION'] = '1'
				os.environ['MTL_SHADER_VALIDATION_ENABLE_ERROR_REPORTING'] = '1'
				os.environ['MTL_SHADER_VALIDATION_FAIL_MODE'] = 'allow'
			# disable os crash dialog
			subprocess.run('defaults write com.apple.CrashReporter DialogType none'.split())

			#Some UTs causes a window popup that hangs the pipeline
			cmd_str = "defaults write -app \'" + app + "\' NSQuitAlwaysKeepsWindows -bool false"
			subprocess.check_output(cmd_str, shell=True)

			retCode = ExecuteTest(command, filename, False, check_ub_error=True)
			logStr = tryReadLog(logFile)
			if logStr:
				print(logStr)
				logCheckPassed = checkLogStr(logStr, startTime, True)
			if retCode != 0:
				loadedLog = False
				# It takes a bit of time to generate a crash report.
				# Try every second, for 20 times. Worst case, we wait 20 seconds.
				for _ in range(20):
					time.sleep(1)
					if os.path.exists(crashReportRoot):
						for reportFilename in os.listdir(crashReportRoot):
							fullPath = os.path.join(crashReportRoot, reportFilename)
							try:
								if os.path.isfile(fullPath) and filename in reportFilename and reportFilename.endswith(".crash"):
									with open(fullPath) as f:
										log = f.read()
										begin = log.find('Crashed:') - 9
										end = log.find('\n\n', begin)
										log = log[begin:end]
										print("***\nCrash Report\n***")
										print(log)
										loadedLog = True
									break
							except Exception as e:
								print(f"Failed to print {fullPath} due to {e}")
						if loadedLog:
							break
				if not loadedLog:
					print("Failed to load crash report file")
			elif benchmarkFrames > 0:
				benchmarkData = RecordBenchmarkFilePath("macOS", filename.split(".")[0], ".")
				print(benchmarkData)

			leaksDetected = FindMemoryLeaks(memleakFile)

		#strip ./ from path and ensure utPath is relative to current directory (ignoring ../ for Aura, Ephemeris, and RTGI)
		utPath = utPath.replace(currDir, '')
		utPath = utPath.strip("/") if utPath.startswith("/") else utPath
		utPath = utPath.replace("/", os.sep)

		#Test screenshots
		if not sanitizer_pass and not browserstackTesting:
			screenshotTestingPassed = TestScreenshots(currDir, utPath, config, xcode_device, True, "ReloadShader")
			fslAnalysisTestingPassed = TestFSLAnalysis(currDir, utPath, config, xcode_device)

		if retCode == 0 and (leaksDetected == True or screenshotTestingPassed == False or logCheckPassed == False or fslAnalysisTestingPassed == False):
			reason = ""
			if leaksDetected == True:
				reason += "Memory Leaks"
			if screenshotTestingPassed == False:
				reason += ", Screenshot testing failed"
			if fslAnalysisTestingPassed == False:
				reason += ", FSL analysis testing failed"
			if logCheckPassed == False:
				reason += ", Log file is outdated"
			
			# Warn (but not fail build step) if screenshot testing fails
			if not screenshotTestingPassed or not fslAnalysisTestingPassed:
				shouldWarn = True

			lastSuccess = successfulTests.pop()
			failedTests.append({'name':lastSuccess['name'], 'gpu':lastSuccess['gpu'], 'reason': reason, 'time':lastSuccess['time']})
			errorOccured = leaksDetected or logCheckPassed == False

		if retCode != RET_CODE_NORMAL and not browserstackTesting:
			errorOccured = True

		#set working dir to initial
		os.chdir(currDir)

	if errorOccured == True:
		return RET_CODE_CRITICAL_ERROR
	elif shouldWarn == True:
		return RET_CODE_SCREENSHOT_TEST_FAILED if not browserstackTesting else RET_CODE_WARNING
	else:
		return RET_CODE_NORMAL

#Helper to create xcodebuild command for given scheme, workspace(full path from current working directory) and configuration(Debug, Release)
#can filter out schemes based on what to skip and will return "" in those cases
def CreateXcodeBuildCommand(skipMacos, skipIos, skipIosCodeSigning,path,scheme,configuration, isWorkspace, ddPath, printBuildOutput, ubsan, asan, tsan):
	logLevel = "-quiet"
	if printBuildOutput:
		logLevel = "-hideShellScriptEnvironment"

	if isWorkspace:
		command = ["xcodebuild",logLevel,"-workspace",path,"-configuration",configuration,"build", "-scheme",scheme]
	else:
		command = ["xcodebuild",logLevel,"-project",path,"-configuration",configuration,"build", "-scheme",scheme]

	if scheme == "BuildAll_iOS":
		iosDeviceId = "7093e4bec07693af33c2894d8c29980585e735b8"
		lines = subprocess.check_output(['ios-deploy', '--detect', '--timeout', '1']).decode().splitlines()
		for line in lines[1:]:
			if 'WIFI' not in line:
				iosDeviceId = line.strip().split(' ')[2]
				break
		command.append("-destination")
		command.append(f"platform=iOS,id={iosDeviceId}")

	#use the -derivedDataPath flag only when custom location is specified by ddPath otherwise use the default location
	if ddPath != 'Null':
		command.append("-derivedDataPath")
		command.append(ddPath)

	if ubsan:
		command.append("-enableUndefinedBehaviorSanitizer")
		command.append("YES")

	if asan:
		command.append("-enableAddressSanitizer")
		command.append("YES")
	elif tsan:
		command.append("-enableThreadSanitizer")
		command.append("YES")

	command.append("-allowProvisioningUpdates")
	command.append("-allowProvisioningDeviceRegistration")

	if skipIosCodeSigning:
		command.extend([
		"CODE_SIGN_IDENTITY=\"\"",
		"CODE_SIGNING_REQUIRED=\"NO\"",
		"CODE_SIGN_ENTITLEMENTS=\"\"",
		"CODE_SIGNING_ALLOWED=\"NO\""])

	if ubsan or asan or tsan:
		command.append(f'CONFIGURATION_BUILD_DIR=BinSanitizers/{configuration}')
		command.append('ONLY_ACTIVE_ARCH=NO')

	return command

def ListDirs(path):
	return [dir for dir in os.listdir(path) if os.path.isdir(os.path.join(path,dir))]

def BuildXcodeProjects(args):
	browserStackFolder = os.getcwd() + os.sep + 'Jenkins' + os.sep + "BrowserStack" + os.sep
	phoneListFile = browserStackFolder + 'test_list.txt'
	ios_bs_test_cnt = GetBrowserStackFilePhoneCount("ios", phoneListFile)
	if arguments.browserstack and not arguments.bsparams and ios_bs_test_cnt <= 0:
		if arguments.bsonly:
			if not arguments.printsteps:
				print("No iOS phones provided while performing solely BrowserStack tests, will skip building for Apple devices.")
			return

	sanitizer_pass = (args.ubsan or args.asan or args.tsan) and not args.assetpipeline
	errorOccured = False
	buildConfigurations = ["Debug", "Release"]

	if args.skipdebugbuild:
		buildConfigurations.remove("Debug")
	if args.skipreleasebuild:
		buildConfigurations.remove("Release")

	#since our projects for macos are all under a macos Xcode folder we can search for
	#that specific folder name to gather source folders containing project/workspace for xcode
	#macSourceFolders = FindFolderPathByName("Examples_3/","macOS_Xcode", -1)
	xcodeProjects = ["/../Custom-Middleware/Examples_3/Ephemeris/macOS_Xcode/Ephemeris.xcodeproj",
					"/../Custom-Middleware/Examples_3/Aura/macOS_Xcode/Aura.xcodeproj",
					"/Examples_3/Visibility_Buffer/macOS_Xcode/Visibility_Buffer/Visibility_Buffer.xcodeproj",
					"/Examples_3/Visibility_Buffer2/macOS_Xcode/Visibility_Buffer2/Visibility_Buffer2.xcodeproj",
					"/Examples_3/Unit_Tests/macOS_Xcode/Unit_Tests.xcworkspace"]

	if not sanitizer_pass:
		xcodeProjects.append("/Common_3/Tools/AssetPipeline/Apple/AssetPipelineCmd.xcodeproj")
		xcodeProjects.append("/../Custom-Middleware/Examples_3/RTGI/macOS_Xcode/RTGI.xcodeproj")

	#if --assetpipeline fully ignore
	if args.assetpipeline and not sanitizer_pass:
		xcodeProjects = ["/Common_3/Tools/AssetPipeline/Apple/AssetPipelineCmd.xcodeproj"]

	#if derivedDataPath is not specified then use the default location
	if args.xcodederiveddatapath == 'Null':
		DDpath = args.xcodederiveddatapath
	else:
		#Custom Derived Data location relative to root of project
		DDpath = os.path.join(os.getcwd(), args.xcodederiveddatapath)
		if not os.path.exists(DDpath):
			#Create a custom directory
			os.mkdir(DDpath)

	for proj in xcodeProjects:
		#get working directory (excluding the xcodeproj in path)
		rootPath = os.getcwd() + os.sep.join(proj.split(os.sep)[0:-1])
		#save current work dir
		currDir = os.getcwd()
		#change dir to xcworkspace location
		os.chdir(rootPath)
		#create command for xcodebuild
		filenameWExt = proj.split(os.sep)[-1]
		filename = filenameWExt.split(os.extsep)[0]
		extension = filenameWExt.split(os.extsep)[1]

		isWorkspace = "xcworkspace" in extension

		if isWorkspace:
			if sanitizer_pass:
				if args.skipiosbuild:
					schemesList = ["SanitizerPass_macOS"]
				else:
					schemesList = ["SanitizerPass"]
			else:
				if args.skipiosbuild:
					schemesList = ["BuildAll_macOS"]
				elif args.skipmacosbuild:
					schemesList = ["BuildAll_iOS"]
				else:
					schemesList = ["BuildAll"]
		else:
			# if we're passing a project instead of a workspace
			# enumate available targets and use them as the scheme destination
			# use targets instead of schemes directly as a scheme might not be active / used by valid target.
			output = ExecuteCommandWOutput(f"xcodebuild -list -project {filenameWExt} -json".split(' '), False)
			output = (b"".join(output)).decode('utf-8')
			try:
				jsonOutput = json.loads(output)
				schemesList = jsonOutput["project"]['targets']
			except Exception as ex:
				print(f"Error loading targets from {filenameWExt} with exception {ex}")
				schemesList = [filename]

			# filter builds based on the cli flags
			if args.skipiosbuild or args.skipmacosbuild:
				filteredSchemeList = []
				for scheme in schemesList:
					if scheme == "SanitizerPass":
						if args.skipiosbuild:
							filteredSchemeList.append("SanitizerPass_macOS")
						else:
							filteredSchemeList.append("SanitizerPass")
					elif scheme == "BuildAll":
						if args.skipiosbuild:
							filteredSchemeList.append("BuildAll_macOS")
						elif args.skipmacosbuild:
							filteredSchemeList.append("BuildAll_iOS")
					elif "iOS" in scheme:
						if not args.skipiosbuild:
							filteredSchemeList.append(scheme)
					else:
						if not args.skipmacosbuild:
							filteredSchemeList.append(scheme)
				schemesList = filteredSchemeList

		for conf in buildConfigurations:
			#will build all targets for vien project
			#canot remove ios / macos for now

			for scheme in schemesList:
				if scheme == "BuildAll" or scheme == "SanitizerPass":
					platformName = "macOS/iOS"
				elif "iOS" in scheme:
					platformName = "iOS"
				else:
					platformName = "macOS"

				if not ShouldRunStep(f'{filename}|{conf}|{platformName}|{scheme}'):
					continue
				# We don't want to delete `Xcode_Cache` for projects built before the current one,
				# so we create a subdirectory inside `XCode_Cache` for each project and use that instead.
				DDPathForProject = DDpath
				if DDpath != 'Null':
					DDPathForProject = os.path.join(DDpath, filename)
					if not os.path.exists(DDPathForProject):
						os.mkdir(DDPathForProject)
				command = CreateXcodeBuildCommand(args.skipmacosbuild,args.skipiosbuild,args.skipioscodesigning,filenameWExt,scheme,conf,isWorkspace,DDPathForProject,args.printbuildoutput,args.ubsan,args.asan,args.tsan)

				sucess = ExecuteBuild(command, filename, conf, platformName)

				if sucess != 0:
					errorOccured = True

		os.chdir(currDir)

	if errorOccured == True:
		return -1
	return 0

#this needs the vulkan environment variables set up correctly
#if they are not in ~/.profile then they need to be set up for every subprocess
#If it is in ~/.profile then it needs to be maintaned by updating the version number in ~/.profile.
def BuildLinuxProjects(args):
	errorOccured = False

	projsToBuild = GetFilesPathByExtension("./Examples_3/","workspace", False)
	# Add Aura, Ephemeris, and RTGI
	projsToBuild.extend(GetFilesPathByExtension("../Custom-Middleware/Examples_3/","workspace", False));
	# Remote editor
	projsToBuild.extend(GetFilesPathByExtension("../Remote-Editor/","workspace", False));

	# Add Asset pipeline project
	if args.assetpipeline:
		#if argument is passed then we do it exlusively
		projsToBuild = GetFilesPathByExtension("./Common_3/Tools/AssetPipeline/","workspace", False)
	else:
		#otherwise just append to existing list of projects to build
		projsToBuild.extend(GetFilesPathByExtension("./Common_3/Tools/AssetPipeline/","workspace", False))

	for projectPath in projsToBuild:
		#get working directory (excluding the workspace in path)
		rootPath = os.sep.join(projectPath.split(os.sep)[0:-1])
		#save current work dir
		currDir = os.getcwd()
		buildSettings = currDir + "/Examples_3/Unit_Tests/SteamOS_CodeLite/build_settings.xml"
		#change dir to workspace location
		os.chdir(rootPath)
		configurations = ["Debug", "Release"]
		listOfDependenciesToSkip = [ "OSBase", "OS", "Renderer","SpirVTools",
									 "LuaManager","AssetPipeline", "astc-encoder", "ozz_base",
									 "ozz_animation","ozz_animation_offline" ]

		for conf in configurations:
			#create command for xcodebuild
			#filename = projectPath.split(os.sep)[-1].split(os.extsep)[0]
			filename = projectPath.split(os.sep)[-1]

			#need to parse xml configuration to get every project
			xmlTree = ET.parse("./"+filename)
			xmlRoot = xmlTree.getroot()

			ubuntuProjects = []
			for child in xmlRoot:
				if child.tag == "Project":
					if child.attrib["Name"] not in listOfDependenciesToSkip:
						ubuntuProjects.append(child.attrib["Name"])

			for proj in ubuntuProjects:
				if not ShouldRunStep(f'{filename}|{proj}|{conf}'):
					continue

				command = ["codelite-make","-w",filename,"-p", proj,"-c",conf, "--settings="+buildSettings]
				#sucess = ExecuteBuild(command, filename+"/"+proj,conf, "Ubuntu")
				sucess = SilentExecuteCommand(command)[0]

				if sucess != 0:
					errorOccured = True
					print("Error: Failed Building the project on Forge Manjaro with status code: 255")

				command = ["/usr/bin/make","-j8", "-e","-f","Makefile"]
				sucess = ExecuteBuild(command, filename+"/"+proj,conf, "Ubuntu")

				if sucess != 0:
					errorOccured = True
					print("Error: Failed Building the project on Forge Manjaro with status code: 255")

		#set working dir to initial
		os.chdir(currDir)

	if errorOccured == True:
		return -1
	return 0

def MakeDir(path, dirName):
	try:
		os.makedirs(path, exist_ok = True)
		print(f"Directory {dirName} created successfully", file=sys.stderr)
	except OSError as error:
		print(f"Directory {dirName} can not be created", file=sys.stderr)
		print(error, file=sys.stderr)

def TestAssetPipeline():

	errorOccured = False

	#manjaro/macos by default, no extension
	filename = "AssetPipelineCmd"

	#this should not be hardcoded but the purpose of the test now its okay
	#also we should have non compressed formats as in. this will not work yet.
	#this could be passed down as args
	textureArgs = ["--in-dds", "--out-dds"]
	platformPath = "Win64/x64"
	#Build for Mac OS (Darwin system)
	if platform.system() == "Darwin":
		textureArgs = ["--in-dds", "--out-ktx"]
		platformPath = "Apple/Bin"
	elif platform.system().lower() == "linux" or platform.system().lower() == "linux2":
		platformPath = "Linux/Bin"
	else: #Windows
		filename = f"{filename}.exe"

	config = "Release"

	#absolute path to pipeline cmd
	#takes into account if we run from different directory
	pipelineCmd = os.path.join(os.getcwd(), os.path.normpath(f"Common_3/Tools/AssetPipeline/{platformPath}/{config}/{filename}"))

	#get parent dir path
	rootPath = os.sep.join(pipelineCmd.split(os.sep)[0:-1])
	exeLoc = "./" + filename

	#relative paths
	artSubmoduleRelativePath = os.path.normpath("../../../../../../Art")
	examplesRelativeResourcePath = artSubmoduleRelativePath
	examplesRelativeProcessedPath = os.path.join(examplesRelativeResourcePath, "ProcessedFiles")

	#absolute paths
	examplesAbsoluteResourcePath = os.path.join(os.getcwd(), os.path.normpath("Art"))
	examplesAbsoluteProcessedPath = os.path.join(examplesAbsoluteResourcePath, "ProcessedFiles")

	#create needed dirs if they don't exist.
	MakeDir(examplesAbsoluteProcessedPath, "ProcessedFiles")
	MakeDir(os.path.join(f"{examplesAbsoluteProcessedPath}/Animation"), "ProcessedFiles/Animation")
	MakeDir(os.path.join(f"{examplesAbsoluteProcessedPath}/Animation/stormtrooper"), "ProcessedFiles/Animation/stormtrooper")
	MakeDir(os.path.join(f"{examplesAbsoluteProcessedPath}/Animation/stormtrooper/animations"), "ProcessedFiles/Animation/stormtrooper/animations")
	MakeDir(os.path.join(f"{examplesAbsoluteProcessedPath}/Textures"), "ProcessedFiles/Textures")
	MakeDir(os.path.join(f"{examplesAbsoluteProcessedPath}/Meshes")  , "ProcessedFiles/Meshes")
	MakeDir(os.path.join(f"{examplesAbsoluteResourcePath}/ZipFiles") , "ZipFiles")

	# cook commands
	processAnimations = [exeLoc, "-pa", "--input", os.path.join(artSubmoduleRelativePath, os.path.normpath("Meshes/stormtrooper/glTF")), "--output", os.path.join(examplesRelativeProcessedPath,"Animation"), "--force", "--recursive"]
	processTextures = [exeLoc, "-pt", "--input", os.path.join(examplesRelativeResourcePath,"Textures"), "--output", os.path.join(examplesRelativeProcessedPath,"Textures"), "--force"] + textureArgs
	processGltf = [exeLoc, "-pgltf", "--input", os.path.join(artSubmoduleRelativePath, "Meshes", "GLTF"), "--output", os.path.join(examplesRelativeProcessedPath,"Meshes"), "--force", "--recursive"]
	processGltfHair = [exeLoc, "-pgltf", "--input", os.path.join(artSubmoduleRelativePath, "Hair", "GLTF"), "--output", os.path.join(examplesRelativeProcessedPath,"Hair"), "--hair", "--force", "--recursive"]
	processWriteZipAll = [exeLoc, "-pwza", "--input", examplesRelativeProcessedPath, "--output", os.path.join(examplesRelativeResourcePath,"ZipFiles"), "--name", "28-ArchiveFileSystem.buny", "--force"]

	# Temporal untill we can process all textures at once
	tempProcessTexture = [ exeLoc, "-pt", "--input-file", os.path.join(examplesRelativeResourcePath, "Textures", "TheForge.png"), "--output", os.path.join(examplesRelativeProcessedPath, "Textures"), "--force"]
	tempProcessTextureDDS = tempProcessTexture + [ "--out-dds" ]
	tempProcessTextureKTX = tempProcessTexture + [ "--out-ktx" ]

	# Temporal untill we process all textures in the asset pipeline
	skyboxTextures = [
		"Skybox_right1",
		"Skybox_left2",
		"Skybox_top3",
		"Skybox_bottom4",
		"Skybox_front5",
		"Skybox_back6",
	]

	if ShouldRunStep(f'TestAssetPipeline|CopySkyboxTextures'):
		MakeDir(os.path.join(examplesAbsoluteProcessedPath, "Textures", "Skybox"), "Skybox")
		skyboxTexturesDestPath = os.path.join(examplesAbsoluteProcessedPath, "Textures", "Skybox")
		for skyboxTexture in skyboxTextures:
			dstTexturePath = os.path.join(examplesAbsoluteResourcePath, "Textures", skyboxTexture)
			srcTexturePath = os.path.join(examplesAbsoluteResourcePath, "Textures")
			try:
				print(f"Copying Skybox texture: {srcTexturePath} to {dstTexturePath}", file=sys.stderr)
				dstFilename = os.path.join(skyboxTexturesDestPath, skyboxTexture)
				shutil.copyfile(os.path.join(srcTexturePath, "dds", skyboxTexture + ".tex"), dstFilename + ".dds")
				shutil.copyfile(os.path.join(srcTexturePath, "ktx", skyboxTexture + ".tex"), dstFilename + ".ktx")
			except Exception as ex:
				print(f"Error Copying {srcTexturePath} to {dstTexturePath}", file=sys.stderr)
				print(ex, file=sys.stderr)
				errorOccured = True

	allCommands = [
		#{"Command":processAnimations,"Label":"Process Animations"},
		#{"Command":processTextures,"Label":"Process Textures"},
		#{"Command":processGltf,"Label":"Process GLTF"},
		#{"Command":processGltfHair,"Label":"Process GLTF Hair"},
		#{"Command":tempProcessTextureDDS, "Label":"Test Process Texture DDS"},
		#{"Command":tempProcessTextureKTX, "Label":"Test Process Texture KTX"},

		# Zip is the last to cover all previously cooked assets
		#{"Command":processWriteZipAll,"Label":"Write Zip"},
	]

	#relative to working directory below
	memleakFile = f"AssetPipeline.memleaks"
	logFile = f"AssetPipeline.log"

	for command in allCommands:
		if not ShouldRunStep(f'TestAssetPipeline|{command["Label"]}'):
			continue

		leaksDetected = False
		logCheckPassed = True

		#save current work dir
		currDir = os.getcwd()
		#change dir to xcodeproj location
		os.chdir(rootPath)
		retCode = -1

		#don't time test for now
		startTime = time.time() - 1.0 # Account for percision error.
		retCode = ExecuteTest(command["Command"], f"{filename} {command['Label']}", False, "", False)

		logStr = tryReadLog(logFile)
		if logStr:
			print(logStr)
			logCheckPassed = checkLogStr(logStr, startTime, True)
		memleaksFilename = os.path.join(os.getcwd(),memleakFile)
		leaksDetected = FindMemoryLeaks(memleaksFilename)
		print("")

		if retCode == 0 and (leaksDetected == True or logCheckPassed == False):
			reason = ""
			if leaksDetected:
				reason += "Memory Leaks"
			if not logCheckPassed:
				reason += ", Log file is outdated"
			lastSuccess = successfulTests.pop()
			failedTests.append({'name':lastSuccess['name'], 'gpu':lastSuccess['gpu'], 'reason':reason, 'time':lastSuccess['time']})
			errorOccured = True

		if retCode != 0:
			errorOccured = True

		#set working dir to initial
		os.chdir(currDir)

	# Copy stormtrooper animation to the Animations folder so that we test it when running UT28_Skinning
	if ShouldRunStep(f'TestAssetPipeline|CopyCookedStormtrooper'):
		try:
			src = os.path.join(examplesAbsoluteProcessedPath, "Animation", "stormtrooper")
			dst = os.path.join(examplesAbsoluteResourcePath, "Animation", "stormtrooper")
			print("Copying cooked stormtrooper animation files: ", src, " -> ", dst, file=sys.stderr)
			shutil.copytree(src, dst, dirs_exist_ok = True)
		except Exception as ex:
			print(f"Couldn't copy stormtrooper converted files to test UT28_Skinning", file=sys.stderr)
			print(ex, file=sys.stderr)
			failedTests.append({'name':'CopyProcessedAnimationFiles', 'gpu':'', 'reason':"shutil.copytree failed", 'time':0})
			errorOccured = True

	if errorOccured == True:
		return -1
	return 0

def TestLinuxProjects(benchmarkFrames):
	errorOccured = False
	shouldWarn = False

	forgeDir = os.getcwd()
	projsToTest = GetFilesPathByExtension("./Examples_3/","workspace", False)
	# Add Aura, Ephemeris, and RTGI
	projsToTest.extend(GetFilesPathByExtension("../Custom-Middleware/Examples_3/","workspace", False));
	# Remote editor
	projsToTest.extend(GetFilesPathByExtension("../Remote-Editor/","workspace", False));

	for projectPath in projsToTest:
		#get working directory (excluding the workspace in path)
		rootPath = os.sep.join(projectPath.split(os.sep)[0:-1])
		#save current work dir
		currDir = os.getcwd()
		#change dir to workspace location
		os.chdir(rootPath)
		configurations = ["Release"] if not arguments.rundebug else ["Debug"]
		for conf in configurations:
			filename = projectPath.split(os.sep)[-1].split(os.extsep)[0]

			#need to parse xml configuration to get every project
			xmlTree = ET.parse("./"+filename + ".workspace")
			xmlRoot = xmlTree.getroot()

			projsToIgnore = [ "OSBase", "OS", "Renderer", "SpirVTools", 
			"ozz_base", "ozz_animation", "ozz_animation_offline", "Assimp", "zlib", "LuaManager", 
			"AssetPipeline", "AssetPipelineCmd", "MeshOptimizer", "19a_CodeHotReload_Game" ]

			ubuntuProjects = []
			ubuntuProjectDirs = []
			for child in xmlRoot:
				if child.tag == "Project" and child.attrib["Name"] not in projsToIgnore:
					ubuntuProjects.append(child.attrib["Name"])
					# get the directory where the project is stored, remove 'projectName.project' from the end
					ubuntuProjectDirs.append(child.attrib["Path"][:-len(child.attrib["Name"] + ".project")])

			workingDir = os.getcwd();
			for projIndex, proj in enumerate(ubuntuProjects):
				logCheckPassed = True
				leaksDetected = False	
				screenshotTestingPassed = True

				exeFolder = os.path.join(os.getcwd(),ubuntuProjectDirs[projIndex],conf)
				exePath = os.path.join(os.getcwd(),ubuntuProjectDirs[projIndex],conf,proj)
				command = [exePath]

				#run with benchmarking mode if specified
				if benchmarkFrames > 0:
					command.append("-b")
					command.append(str(benchmarkFrames))

				if not ShouldRunStep(f'{proj}|{conf}'):
					continue

				os.chdir(exeFolder)
				startTime = time.time() - 1.0 # Account for percision error
				retCode = ExecuteTest(command, proj, False, "", True)
				os.chdir(workingDir)

				#strip ./ from path (excluding ../ for Custom-Middleware projects)
				utPath = os.path.join(rootPath,ubuntuProjectDirs[projIndex],conf)
				utPath = utPath.removeprefix('./') if utPath.startswith('./') else utPath
				utPath = utPath.replace("/", os.sep)

				if retCode != 0:
					errorOccured = True
				
				logFilename = os.path.join(os.getcwd(),proj,conf,GetLogFile(proj))
				logStr = tryReadLog(logFilename)
				if logStr:
					print(logStr)
					logCheckPassed = checkLogStr(logStr, startTime, True)
				memleaksFilename = os.path.join(os.getcwd(),proj,conf,GetMemLeakFile(proj))
				leaksDetected = FindMemoryLeaks(memleaksFilename)

				#Test screenshots
				screenshotTestingPassed = TestScreenshots(currDir, utPath, conf, "linux", True, "ReloadShader")
				fslAnalysisTestingPassed = TestFSLAnalysis(currDir, utPath, conf, "linux")

				if not errorOccured and (leaksDetected == True or screenshotTestingPassed == False or logCheckPassed == False or fslAnalysisTestingPassed == False):
					reason = ""
					if leaksDetected == True:
						reason += "Memory Leaks"
					if screenshotTestingPassed == False:
						reason += ", Screenshot testing failed"
					if fslAnalysisTestingPassed == False:
						reason += ", FSL analysis testing failed"
					if logCheckPassed == False:
						reason += ", Log file is outdated"
					
					if not screenshotTestingPassed or not fslAnalysisTestingPassed:
						shouldWarn = True

					lastSuccess = successfulTests.pop()
					failedTests.append({'name':lastSuccess['name'], 'gpu':lastSuccess['gpu'], 'reason':reason, 'time':lastSuccess['time']})
					errorOccured = leaksDetected or logCheckPassed == False
				
				if not errorOccured and benchmarkFrames > 0:
					benchmarkData = RecordBenchmarkFilePath("Manjaro", proj, os.path.join(os.getcwd(),proj,conf))
					print(benchmarkData)

		#set working dir to initial
		os.chdir(currDir)

	if errorOccured == True:
		return RET_CODE_CRITICAL_ERROR
	elif shouldWarn == True:
		return RET_CODE_SCREENSHOT_TEST_FAILED
	else:
		return RET_CODE_NORMAL

#renames log file to use GPU name, that way multiple runs generate different files
def AppendToLogFilename(logName, stringToAppend):
	logNameWithoutExt = logName.split('.')[0]
	#avoid path errors due to special chars
	stringToAppend = stringToAppend.replace(" ", "_").replace("/","-").replace("\\","-")
	newLogName = logNameWithoutExt + stringToAppend + ".log"
	if os.path.exists(logName):
		try:
			if os.path.exists(newLogName):
				print("Removing existing {0}".format(newLogName))
				os.remove(newLogName)
			os.rename(logName, newLogName)
		except Exception as ex:
			print("Error Renaming {0} to {1}".format(logName, newLogName))
			print(ex)

def GetWinDbgLogFile(exeFilePath) -> str:
	logFile = GetLogFile(exeFilePath)
	logFile = logFile[:-4]                  # Remove .log
	logFile = f'{logFile}.exe.WinDbgX.log'  # Point at WinDbgX log
	return logFile

def PrintAndCheckWindowsLog(exeFilePath) -> int:
	if arguments.fslanalysisonly:
		return RET_CODE_NORMAL
	
	winDbgLogFile = GetWinDbgLogFile(exeFilePath)
	if not os.path.exists(winDbgLogFile):
		print(f"Log file doesn't exist: {winDbgLogFile}")
		return RET_CODE_CRITICAL_ERROR


	hasException = False
	hasValidationErrors = False
	hasValidationWarnings = False
	exitedCleanly = False
	isVulkanAPI = False
	numDxValidationErrors = 0 # total D3D errors 

	with open(winDbgLogFile) as f:
		for line in f:
			print(line, end="")
		
			if("Vulkan" in line): 
				isVulkanAPI = True

			if(isVulkanAPI and ("EXECUTION ERROR #538" in line)): # do not count validation error #538 in Vulkan API mode.
				numDxValidationErrors -= 1

			if ("D3D12 ERROR" in line) or ("D3D11 ERROR" in line):
				numDxValidationErrors += 1
			elif ("D3D12 WARNING" in line):
				hasValidationWarnings = True
			elif ("D3D11 WARNING" in line) and not (re.search(r"D3D11 WARNING: Live ID3D11Device at 0x[0-9A-F]+, Refcount: 2 \[ STATE_CREATION WARNING #441: LIVE_DEVICE\]", line)):
				hasValidationWarnings = True
			elif not ".echo [TF_PYBUILD_MARKER] " in line:
				if "[TF_PYBUILD_MARKER] Hit exception" in line:
					hasException = True
				elif "[TF_PYBUILD_MARKER] Exiting process" in line:
					exitedCleanly = True

	hasValidationErrors = numDxValidationErrors > 0

	if hasException:
		print("WinDbg exception detected in log")
		return RET_CODE_CRITICAL_ERROR
	elif not exitedCleanly:
		print("Couldn't find clean exit message in log")
		return RET_CODE_CRITICAL_ERROR
	elif hasValidationErrors:
		print("D3D validation errors detected in log")
		return RET_CODE_CRITICAL_ERROR  
	elif hasValidationWarnings:
		print("D3D validation warnings detected in log") # TEMP these probably should be errors. Look at logs generated by UT9a.
		return RET_CODE_WARNING  

	return RET_CODE_NORMAL

def TestNRCProjects(useActiveGpuConfig, benchmarkFrames):
	returnCode: int = RET_CODE_NORMAL
	allScreenshotTestingPassed: bool = True
	allLogsPresent: bool = True

	projects = GetFilesPathByExtension("../Custom-Middleware/Examples_3/NRC/","exe", False);

	fileList = []

	projConfig = "Release" if not arguments.rundebug else "Debug"
	for proj in projects:
		#we don't want to build Xbox one solutions when building PC
		#we don't want to run ImageConvertTools when building PC
		#we don't want to run AssetPipelineCmd when building PC
		if "PC_VS2019" in proj and projConfig in proj and not "ImageConvertTools" in proj and not "AssetPipelineCmd" in proj:
			fileList.append(proj)

	for proj in fileList:
		filename = proj.split(os.sep)[-1]
		if not ShouldRunStep(filename[:-4]):
			continue

		basePath = os.getcwd()

		#get current path for sln file
		#strip the . from ./ in the path (excluding ../ for Custom-Middleware projects)
		#replace / by the os separator in case we need // or \\
		
		rootPath = os.getcwd() + os.sep + (proj.removeprefix("./") if proj.startswith("./") else proj)
		rootPath = rootPath.replace("/",os.sep)
		#need to get root folder of path by stripping the filename from path
		rootPath = rootPath.split(os.sep)[0:-1]
		rootPath = os.sep.join(rootPath)

		#save root directory where python is executed from
		currDir = os.getcwd()
		#change working directory to sln file
		os.chdir(rootPath)

		origFilename = filename

		# Run under WinDbgX
		winDbgInitScript = os.path.join(currDir, "Jenkins\\windbg_init_script.txt")
		command = ["WinDbgX", "-logo", f'{filename}.WinDbgX.log', "-v", "-c", f'$<{winDbgInitScript}']
		command.append(filename)

		isBuny: bool = "buny" in proj

		#run with benchmarking mode if specified
		if isBuny:
			command.append("benchmark")
		elif benchmarkFrames > 0:
			command.append("-b")
			command.append(str(benchmarkFrames))

		if "Dx12" in proj:
			filename = "Dx12_" + filename

		parentFolder = proj.split(os.sep)[1]

		# get the memory leak file path
		memleakFile = GetMemLeakFile(origFilename)
		# delete the memory leak file before execute the app
		if os.path.exists(memleakFile):
			os.remove(memleakFile)
		
		if useActiveGpuConfig == True and "hlslparser" not in proj:
			currentGpuRun = 0
			resultGpu = selectActiveGpuConfig(currDir, parentFolder,origFilename,currentGpuRun)
			while resultGpu['running'] == True:
				ExecuteTest(command, filename, False, resultGpu['lineMatch'])
				#rename log file to have gpu info in name
				returnCode = PrintAndCheckWindowsLog(origFilename)
				if returnCode == RET_CODE_CRITICAL_ERROR:
					break

				currentGpuRun += 1
				AppendToLogFilename(origFilename.split(".")[0] + ".log", resultGpu['lineMatch'].split(";")[3])
				resultGpu = selectActiveGpuConfig(currDir, parentFolder,origFilename,currentGpuRun)
		else:
			ExecuteTest(command, filename,False)
			returnCode = PrintAndCheckWindowsLog(origFilename)

		originalReturnCode = returnCode

		# Check for memory leaks
		if returnCode != RET_CODE_CRITICAL_ERROR and FindMemoryLeaks(memleakFile):
			returnCode = RET_CODE_CRITICAL_ERROR

		#strip ./ from path (excluding ../ for Custom-Middleware projects)
		utPath = os.path.dirname(proj)
		utPath = utPath.removeprefix('./') if utPath.startswith("./") else utPath
		utPath = utPath.replace("/", os.sep)

		config = "Release" if "Release" in proj else "Debug"

		startAdditionalTests = returnCode != RET_CODE_CRITICAL_ERROR
		
		# Test screenshots
		if startAdditionalTests and not TestScreenshots(basePath, utPath, config, "windows", True, "ReloadShader"):
			returnCode = RET_CODE_SCREENSHOT_TEST_FAILED

		# Test FSL analysis
		if startAdditionalTests and not TestFSLAnalysis(basePath, utPath, config, "windows"):
			returnCode = RET_CODE_SCREENSHOT_TEST_FAILED

		if returnCode != RET_CODE_NORMAL:
			reason: str = "Unknown error"
			if returnCode == RET_CODE_WARNING:
				reason = "warning"
			elif returnCode == RET_CODE_CRITICAL_ERROR:
				reason = "error"

			if originalReturnCode == RET_CODE_NORMAL:
				lastSuccess = successfulTests.pop()
				failedTests.append({'name':lastSuccess['name'], 'gpu':lastSuccess['gpu'], 'reason':reason, 'time':lastSuccess['time']})

		if returnCode != RET_CODE_CRITICAL_ERROR and benchmarkFrames > 0:
			benchmarkData = RecordBenchmarkFilePath("Windows", origFilename.split(".")[0], ".")
			print(benchmarkData)

		os.chdir(currDir)

	return returnCode

def TestWindowsProjects(useActiveGpuConfig, benchmarkFrames):
	returnCode: int = RET_CODE_NORMAL
	allScreenshotTestingPassed: bool = True
	allLogsPresent: bool = True

	projects = GetFilesPathByExtension("./Examples_3","exe",False)
	# Add Aura, Ephemeris, and RTGI
	projects.extend(GetFilesPathByExtension("../Custom-Middleware/Examples_3/","exe", False));
	# Remote editor
	projects.extend(f for f in GetFilesPathByExtension("../Remote-Editor/","exe", False) if  "adb.exe" not in f.lower());
	fileList = []

	projConfig = "Release" if not arguments.rundebug else "Debug"
	for proj in projects:
		#we don't want to build Xbox one solutions when building PC
		#we don't want to run ImageConvertTools when building PC
		#we don't want to run AssetPipelineCmd when building PC
		if "PC_VS2019" in proj and projConfig in proj and not "ImageConvertTools" in proj and not "AssetPipelineCmd" in proj:
			fileList.append(proj)

	for proj in fileList:
		filename = proj.split(os.sep)[-1]
		if not ShouldRunStep(filename[:-4]):
			continue

		basePath = os.getcwd()

		#get current path for sln file
		#strip the . from ./ in the path (excluding ../ for Custom-Middleware projects)
		#replace / by the os separator in case we need // or \\
		
		rootPath = os.getcwd() + os.sep + (proj.removeprefix("./") if proj.startswith("./") else proj)
		rootPath = rootPath.replace("/",os.sep)
		#need to get root folder of path by stripping the filename from path
		rootPath = rootPath.split(os.sep)[0:-1]
		rootPath = os.sep.join(rootPath)

		#save root directory where python is executed from
		currDir = os.getcwd()
		#change working directory to sln file
		os.chdir(rootPath)

		origFilename = filename

		# Run under WinDbgX
		winDbgInitScript = os.path.join(currDir, "Jenkins\\windbg_init_script.txt")
		command = ["WinDbgX", "-logo", f'{filename}.WinDbgX.log', "-v", "-c", f'$<{winDbgInitScript}']
		command.append(filename)

		isBuny: bool = "buny" in proj

		#run with benchmarking mode if specified
		if isBuny:
			command.append("benchmark")
		elif benchmarkFrames > 0:
			command.append("-b")
			command.append(str(benchmarkFrames))

		if "ReleaseVk" in proj:
			filename = "VK_" + filename
		elif "Dx11" in proj:
			filename = "Dx11_" + filename
		elif "Dx12" in proj:
			filename = "Dx12_" + filename

		parentFolder = proj.split(os.sep)[1]

		# get the memory leak file path
		memleakFile = GetMemLeakFile(origFilename)
		# delete the memory leak file before execute the app
		if os.path.exists(memleakFile):
			os.remove(memleakFile)
		
		if useActiveGpuConfig == True and "hlslparser" not in proj:
			currentGpuRun = 0
			resultGpu = selectActiveGpuConfig(currDir, parentFolder,origFilename,currentGpuRun)
			while resultGpu['running'] == True:
				ExecuteTest(command, filename, False, resultGpu['lineMatch'])
				#rename log file to have gpu info in name
				returnCode = PrintAndCheckWindowsLog(origFilename)
				if returnCode == RET_CODE_CRITICAL_ERROR:
					break

				currentGpuRun += 1
				AppendToLogFilename(origFilename.split(".")[0] + ".log", resultGpu['lineMatch'].split(";")[3])
				resultGpu = selectActiveGpuConfig(currDir, parentFolder,origFilename,currentGpuRun)
		else:
			ExecuteTest(command, filename,False)
			returnCode = PrintAndCheckWindowsLog(origFilename)

		originalReturnCode = returnCode

		# Check for memory leaks
		if returnCode != RET_CODE_CRITICAL_ERROR and FindMemoryLeaks(memleakFile):
			returnCode = RET_CODE_CRITICAL_ERROR

		#strip ./ from path (excluding ../ for Custom-Middleware projects)
		utPath = os.path.dirname(proj)
		utPath = utPath.removeprefix('./') if utPath.startswith("./") else utPath
		utPath = utPath.replace("/", os.sep)

		config = "Release" if "Release" in proj else "Debug"

		startAdditionalTests = returnCode != RET_CODE_CRITICAL_ERROR
		
		# Test screenshots
		if startAdditionalTests and not TestScreenshots(basePath, utPath, config, "windows", True, "ReloadShader"):
			returnCode = RET_CODE_SCREENSHOT_TEST_FAILED

		# Test FSL analysis
		if startAdditionalTests and not TestFSLAnalysis(basePath, utPath, config, "windows"):
			returnCode = RET_CODE_SCREENSHOT_TEST_FAILED

		if returnCode != RET_CODE_NORMAL:
			reason: str = "Unknown error"
			if returnCode == RET_CODE_WARNING:
				reason = "warning"
			elif returnCode == RET_CODE_CRITICAL_ERROR:
				reason = "error"

			if originalReturnCode == RET_CODE_NORMAL:
				lastSuccess = successfulTests.pop()
				failedTests.append({'name':lastSuccess['name'], 'gpu':lastSuccess['gpu'], 'reason':reason, 'time':lastSuccess['time']})

		if returnCode != RET_CODE_CRITICAL_ERROR and benchmarkFrames > 0:
			benchmarkData = RecordBenchmarkFilePath("Windows", origFilename.split(".")[0], ".")
			print(benchmarkData)

		os.chdir(currDir)

	return returnCode

def GetGdkDir():
	return os.environ['GameDK'] + 'bin\\'

def TestXboxProjects(benchmarkFrames):
	# xbconfig Key[=[Value]] [Key[=[Value]] ...] [/X[[:]address]] [/D]
	# xbapp [command-independent-options] <command> [command-specific-options]
	# /X address -> Specifies the address of the console to connect to. This does not change the default console.
	# -----------------------------------------------------------------------------------------------------------
	# Note that the IP address is specified differently depending on the executable!
	# xbconfig keyvaluepairs /X192.168.0.205
	# xbapp /X 192.168.0.205 terminate appidentifier

	errorOccured = False
	shouldWarn = False

	basePath = os.getcwd()

	FNULL = open(os.devnull, 'w')

	#Get console IP
	consoleIP = ""
	gdkDir = GetGdkDir()
	command = [gdkDir+'xbconnect', '/QG']
	output = subprocess.Popen(command, stdin=None, stdout=subprocess.PIPE, stderr=FNULL)
	output = output.communicate()[0]
	connection = re.search(b'Connections at (.+?), ', output)
	if connection:
		consoleIP = connection.group(1)
		consoleIP = consoleIP.decode('utf-8')

	for output_line in output.split(b'\n'):
		if b"TITLE: Unreachable." in output_line:
			print ("Unable to connect to: "+consoleIP)
			return 1

	#Test for DashBoard
	pslist = subprocess.check_output([gdkDir+'xbtlist']).decode()
	isDashboard = 'Xbox.Dashboard' in pslist
	if not isDashboard:
		print("WARNING: as of \'May 2020 GXDK\' using DevHome in CI is known to be unstable (this can crash the devkit).\n"
		"Please set (in GDK Manager or web UI) \'Settings/Preference/Default Home Experience\' to \'Retail Home\'.", file=sys.stderr)

	#get correct dashboard package name
	homePackageName = "Xbox.Dashboard_8wekyb3d8bbwe!Xbox.Dashboard.Application" if isDashboard == True else "Microsoft.Xbox.DevHome_8wekyb3d8bbwe!App"
	applist = subprocess.check_output([gdkDir+'xbapp', "list", "/includesystem"]).decode().splitlines()
	for line in applist:
		if isDashboard == True and "Dashboard" in line and "Application" in line:
			homePackageName = line.strip()
			print(line, file=sys.stderr)
			break
		elif isDashboard == False and "DevHome" in line and "Application" in line:
			homePackageName = line.strip()
			print(line, file=sys.stderr)
			break

	#Cleanup the shared folders before launching the test
	crashdump_path = '\\\\'+consoleIP+"\\SystemScratch\\LocalDumps"
	screenshots_path = '\\\\'+consoleIP+"\\SystemScratch\\Screenshots"
	shaderFolder = 	'\\\\'+consoleIP+"\\SystemScratch\\CompiledShaders"
	gpuCrashInfoFilePath = '\\\\'+consoleIP+"\\SystemScratch\\gpuhang-latest.xhit"
	cleanupList = ["CompiledShaders","PipelineCaches","SDF", "LocalDumps", "Screenshots"]

	def getCrashDumpFilePaths():
		paths = []
		try:
			extensions = ( '*.dmp', '*.mdmp' )
			for ext in extensions:
				searchPath = os.path.join(crashdump_path, ext)
				paths.extend(glob.glob(searchPath))
		except Exception as ex:
			paths = []
			print(ex, file=sys.stderr)
		return paths

	def cleanupSharedFiles():
		for dir in cleanupList:
			fullDir = '\\\\'+consoleIP+"\\SystemScratch\\"+dir
			if os.path.exists(fullDir):
				shutil.rmtree(fullDir)
			if not os.path.exists(fullDir):
				os.makedirs(fullDir)

	def printXBoxStackTrace():
		cdbPath = os.path.join("C:\\Program Files (x86)\\Windows Kits\\10\\Debuggers\\x64\\kd.exe")
		gdkSymbolPath = os.path.join(os.getenv("GXDKLatest"), "gameKit\\symbols")
		exeSymbolPath = os.path.join(appRoot, "..\\..\\..\\..\\Release") # The PDB file isn't in Image/Loose
		exeSymbolPath = os.path.realpath(exeSymbolPath)
		cdbCommand = [cdbPath, "-z", dumpFilePath, "-y", gdkSymbolPath, "-i", exeSymbolPath, "-lines", "-c", ".lines -e;!analyze -v;qd"]
		timeoutSeconds = 60
		print(f"Executing CDB Command: {toCommandString(cdbCommand)}")
		cdbOutput = subprocess.run(cdbCommand, capture_output=True, universal_newlines=True, timeout=timeoutSeconds).stdout
		shouldPrint = False
		prevEmpty = False
		for line in cdbOutput.splitlines():
			# Don't allow 2 empty lines in a row
			empty = len(line.strip()) == 0 # unsure why line.isspace() doesn't work here
			if empty and prevEmpty:
				continue

			lineTest = line.lower().lstrip()
			if "unable to" in lineTest:
				continue

			skipLine = False
			ignoredStartStrings = [ 
				"key  :",
				"value:",
				"natvis script",
				"os_version:",
				"buildlab_str:",
				"osplatform_type:",
				"osname:",
				"failure_id_hash:",
				"microsoft (r) windows debugger version",
				"copyright (c) microsoft corporation. all rights reserved.",
				"..............................................",
				"line number information will be loaded",
				"*                        exception analysis                                   *",
				"*******************************************************************************",
				"key_values_string:" ]
			for ignoredStartString in ignoredStartStrings:
				if lineTest.startswith(ignoredStartString):
					skipLine = True
					break
			if skipLine:
				continue

			print(line)
			prevEmpty = empty

	if ShouldRunStep(f'SetupXbox'):
		cleanupSharedFiles()

		command = [gdkDir+'xbconfig','EnableKernelDebugging=true',"/X"+consoleIP]
		subprocess.run(command, check=True)

		#Set console setting to genereate crash dumps
		command = [gdkDir+'xbconfig','CrashDumpType=mini',"/X"+consoleIP]
		subprocess.run(command, check=True)

	projConfig = "Release" if not arguments.rundebug else "Debug"
	#get paths for exe in Loose folder
	projects = GetFilesPathByExtension("Xbox\\Examples_3", "exe", False)
	# Remote editor
	projects.extend(GetFilesPathByExtension("Xbox\\Common_3\\Tools\\RemoteServer", "exe", False))
	fileList = []
	filenameList = []
	for proj in projects:
		if "XBOX_VS2019" in proj:# and projConfig in proj:
			if "Loose" in proj and projConfig in proj:
				fileList.append(os.path.dirname(proj))
				filename = proj.split('\\')
				filename = filename[len(filename)-1]
				filenameList.append(filename)

	#Launch the registered apps
	for filename, appRoot in zip(filenameList, fileList):
		if not ShouldRunStep(f'TestXboxApp|{filename}'):
			continue

		#register app on xbox
		print ("Registering Network Share: " + appRoot)
		command = [gdkDir+'xbapp', "registernetworkshare",appRoot]
		output = XBoxCommand(command, False)

		#Extract App Name from output
		appName = "InvalidAppName"
		for item in output:
			if "Game" in item:
				appName = item.strip()
				print ("Successfully registered: " + appName)
		if appName == "InvalidAppName":
			print ("Failed to register network share: " + appRoot)
			failedTests.append({'name':filename, 'gpu':"", 'reason':"Invalid app name", 'time':0.0})
			errorOccured = True
			continue

		print ("")

		filenameWithoutExe = filename.split('.exe')[0]

		screenshotTestingPassed = True

		#wait for home to run. something is probably wrong by that point
		command = [gdkDir+'xbapp', "/X", consoleIP, "query", homePackageName]
		commandLaunchHome = [gdkDir+'xbapp', "/X", consoleIP, "launch", homePackageName]
		timeout = time.time() + float(60)
		backAtHome = False
		print("Waiting for Dashboard to run.")
		while (backAtHome != True) and time.time() < timeout:
			output = XBoxCommand(command, False)
			if 'running' in output[0]:
				backAtHome = True
			else:
				XBoxCommand(commandLaunchHome, True)
				time.sleep(0.5)

		if backAtHome == False:
			print("Xbox did not go back to home before launching.")
			print("Aborting test as it will fail.")
			return -1
		print("Dashboard running")

		# Delete any previous GPU crash info file that we failed to rename
		if os.path.isfile(gpuCrashInfoFilePath):
			os.remove(gpuCrashInfoFilePath)

		# Get existing crash dumps
		oldDumpPaths = getCrashDumpFilePaths()
		oldDumpCount = len(oldDumpPaths)

		command = [gdkDir+'xbapp', "/X", consoleIP, "launch", appName]

		if benchmarkFrames > 0:
			command.append("-b")
			command.append(str(benchmarkFrames))

		# Start capturing output right before we start the app
		# The env var is "GameDK" but Python expects all caps for its dictionaries on Windows
		dbgCapProc = None
		dbgCapFile = None
		dbgCapFilePath = os.path.join(os.getenv("TEMP"), f'xbdbgcap_{appName}.log')
		try:
			dbgCapFile = open(dbgCapFilePath, "w")
			gdkEnv = os.environ.copy()
			gdkEnv["PATH"] = gdkEnv["PATH"] + ";" + gdkEnv["GAMEDK"] + "bin"
			dbgCapProc = subprocess.Popen(["Xbox\\Common_3\\Tools\\DebugCapture\\xbdbgcap.exe", consoleIP], shell=True, env=gdkEnv, text=True, stdin=subprocess.PIPE, stdout=dbgCapFile, stderr=subprocess.STDOUT)
		except Exception as ex:
			print("Error: failed to start xbdbgcap")
			print(ex)

		startTime = time.time()
		output = XBoxCommand(command)
		print(output)
		#Make sure app launches
		if len(output) < 2 or not "successfully" in output[1]:
			errorOccured = True
			command = [gdkDir+'xbapp', "/X", consoleIP, "terminate", appName]
			output = XBoxCommand(command)
			print ("The operation failed")
			failedTests.append({'name':appName, 'gpu':"", 'reason':"Failed to launch app", 'time':time.time()-startTime})
			continue

		command = [gdkDir+'xbapp', "/X", consoleIP, "query", appName]
		isRunning = int(1)
		testingComplete = False
		dumpFilePath = "NoNewCrashDumpWasFound"
		timedOut = False
		dumpFileFound = False
		crashed = False

		#Check if app terminatese or times out
		print("Waiting for App to terminate")
		timeout = time.time() + float(maxIdleTime)
		while isRunning != 0 and time.time() < timeout:
			output = XBoxCommand(command, False)
			if 'unknown' in output[0]:
				print("App successfully terminated.")
				isRunning = 0
			else:
				time.sleep(0.2)
				if 'constrained' in output[0]:
					crashed = True

		if crashed:
			print("Expecting to find a crash dump because the app was being contrained")

		elapsedTime = time.time() - startTime

		leaksDetected = False

		utPath = appRoot
		utPath = utPath.replace("/",os.sep)
		config = "Release" if "Release" in appRoot else "Debug"

		# Timeout Error
		if isRunning != 0:
			timedOut = True
			errorOccured = True
			print ("Timeout: " + appName + "\n")
			# The docs say to use suspend -> 1+ second wait -> terminate
			# The suspend command will generate a dump file
			command = [gdkDir+'xbapp', "/X", consoleIP, "suspend", appName]
			output = XBoxCommand(command)
			time.sleep(2.0)
			command = [gdkDir+'xbapp', "/X", consoleIP, "terminate", appName]
			output = XBoxCommand(command)
			failedTests.append({'name':appName, 'gpu':"", 'reason':"Runtime failure", 'time':elapsedTime})
		else:
			testingComplete = True

			# get the memory leak file path
			systemScratchPath = '\\\\'+consoleIP+'\\'+'SystemScratch'+'\\'
			memleakPath = systemScratchPath + filenameWithoutExe + ".memleaks"

			if testingComplete and benchmarkFrames > 0:
				benchmarkData = RecordBenchmarkFilePath("Xbox", filenameWithoutExe, systemScratchPath)
				print(benchmarkData)

			leaksDetected = FindMemoryLeaks(memleakPath)

			#Copy screenshot directory to PC
			dst = os.path.join(appRoot, "Screenshots")
			command = ["xcopy", screenshots_path, dst, "/s", "/e", "/Y", "/i"]
			output = subprocess.run(command)

		# Ask the app to terminate, wait 1 second, only keep the stdout data from the returned tuple
		appLog = ""
		if dbgCapProc is not None:
			try:
				dbgCapProc.communicate(input="q\n", timeout=1)
				if dbgCapFile is not None:
					dbgCapFile.close()
					appLog = tryReadLog(dbgCapFilePath)
			except Exception as ex:
				print("Error: failed to close xbdbgcap with .communicate()")
				print(ex)
				try:
					dbgCapProc.kill()
				except Exception as ex:
					print("Error: failed to kill xbdbgcap with .kill()")
					print(ex)

		# Other than status, we can also check the debug output to be notified of a crash
		if not crashed:
			appLogLower = appLog.lower()
			if "crash dump has ended" in appLogLower or "crash dump has begun" in appLogLower:
				crashed = True
		if crashed:
			testingComplete = False

		# Create a crash dump folder if it doesn't exist
		if not os.path.exists(crashdump_path):
			os.mkdir(crashdump_path)

		# Wait for crash dump folder to be discoverable
		command = ["cmd", "/c", "dir", crashdump_path]
		rc = 1
		while rc != 0:
			rc = subprocess.call(command, stdin=None, stdout=FNULL, stderr=FNULL)

		# We wait a bit to give the OS time to create/write the dump file
		# Check every second and stop early if the dump count has increased
		newDumpPaths = []
		newDumpCount = 0
		dumpDiscoveryAttempts = 15 if crashed else 3
		for i in range(dumpDiscoveryAttempts):
			time.sleep(1.0)
			newDumpPaths = getCrashDumpFilePaths()
			newDumpCount = len(newDumpPaths)
			if newDumpCount > oldDumpCount:
				break

		# Has a new crash dump been generated?
		dumpFilePaths = []
		if (newDumpCount > oldDumpCount):
			for path in newDumpPaths:
				# It's an old crash dump?
				if path in oldDumpPaths:
					continue
				# Note: the dump files do __not__ always contain the name of the program
				# Yes, I have seen this happen in production for real
				dumpFilePaths.append(path)
				testingComplete = False
				dumpFileFound = True

		# Pick the first one with the app's name in it,
		# otherwise pick the one at index 0
		appNameFound = False
		for path in dumpFilePaths:
			if filenameWithoutExe.lower() in path.lower():
				dumpFilePath = path
				appNameFound = True
				break
		if len(dumpFilePaths) > 0 and not appNameFound:
			dumpFilePath = dumpFilePaths[0]
		if dumpFileFound:
			print("Crash dump file found: " + dumpFilePath)

		# Detect GPU crashes so we can fail the test, then rename the crash report file
		hasGpuCrashed = False
		newGpuCrashInfoFilePath = ""
		try:
			if os.path.isfile(gpuCrashInfoFilePath):
				crashed = True
				testingComplete = False
				hasGpuCrashed = True
				newGpuCrashInfoFilePath = '\\\\' + consoleIP + f"\\SystemScratch\\{appName}.xhit"
				os.rename(gpuCrashInfoFilePath, newGpuCrashInfoFilePath)
		except Exception as ex:
			print("Error: failed to detect/rename GPU crash report file")
			print(ex)

		# Print the application's log
		print("")
		if len(appLog) > 0:
			print("Log from captured debug output:")
			print(appLog)
		else:
			print("Log from local file:")
			logFilePath = f"\\\\{consoleIP}\\SystemScratch\\" + filenameWithoutExe + ".log"
			if os.path.exists(logFilePath) and os.path.isfile(logFilePath):
				with open(logFilePath) as f:
					print(f.read())

		# We evaluate success only after we've searched for a new dump file
		# Without this, the tests will sometimes pass

		#Test screenshots
		screenshotTestingPassed = TestScreenshots(basePath, utPath, config, "xbox", True, "ReloadShader")
		fslAnalysisTestingPassed = TestFSLAnalysis(basePath, utPath, config, "xbox")

		if testingComplete and (leaksDetected == True or screenshotTestingPassed == False or fslAnalysisTestingPassed == False):
			reason = ""
			if leaksDetected == True:
				reason += "Memory Leaks"
			if screenshotTestingPassed == False:
				reason += ", Screenshot testing failed"
			if fslAnalysisTestingPassed == False:
				reason += ", FSL analysis testing failed"

			if not screenshotTestingPassed or not fslAnalysisTestingPassed:
				shouldWarn = True

			errorOccured = leaksDetected
			failedTests.append({'name':appName, 'gpu':"", 'reason':reason, 'time':elapsedTime})
		elif testingComplete:
			print ("Successfully ran " + appName + "\n")
			successfulTests.append({'name': appName, 'gpu': "", 'time':elapsedTime})
		else:
			errorOccured = True
			print ("Application Terminated Early: " + appName + "\n")
			failedTests.append({'name': appName, 'gpu': "", 'reason': "Runtime failure", 'time':elapsedTime})

		def toCommandString(command) -> str:
			quotedCommand = [f'"{x}"' for x in command]
			return f"& {' '.join(quotedCommand)}"

		if dumpFileFound == True:
			if timedOut == True:
				print("Error: application timed out")
			else:
				print("Error: application crashed")
			print("Stack Trace:")
			printXBoxStackTrace()
		elif timedOut == True:
			print("Error: application timed out")
			print("Error: failed to generate/locate (mini)dump file")
		elif crashed == True:
			print("Error: application crashed")
			print("Error: failed to generate/locate (mini)dump file")
		if hasGpuCrashed:
			print("Error: the GPU crashed, open " + newGpuCrashInfoFilePath + " in PIX for more info")

		cleanupSharedFiles()

	#Copy crash dumps to PC and delete shared folders from the console
	if ShouldRunStep("CopyXboxDumpsToPC"):
		try:
			command = ["xcopy", crashdump_path, "C:\\dumptemp\\", "/s", "/e"]
			subprocess.run(command, check=True)
			shutil.copytree("C:\\dumptemp", "C:\\XboxOneCrashDumps")
			shutil.rmtree("C:\\dumptemp")
			shutil.rmtree(crashdump_path)
			os.makedirs(crashdump_path)
		except Exception as ex:
			print("Error ocurred copying crash dumps back to C:\\dumptemp")
			print(ex)
	FNULL.close()

	if errorOccured == True:
		return RET_CODE_CRITICAL_ERROR
	elif shouldWarn == True:
		return RET_CODE_SCREENSHOT_TEST_FAILED
	else:
		return RET_CODE_NORMAL

def NXConnectToTarget(SwitchTarget="Switch-Jenkins_current"):
	
	switchToolsDir = os.environ['NINTENDO_SDK_ROOT'] + '/Tools/CommandLineTools/'
	controlTargetExe = os.path.join(switchToolsDir, "ControlTarget.exe")

	listDefaultCommand = [controlTargetExe, "get-default"]
	listTargetsCommand = [controlTargetExe, "list-target"]
	targetsOutput = XBoxCommand(listTargetsCommand) 
	targetDevice = ""
	for line in targetsOutput:
		parsedLine = line
		#not sure if we want to hardcode this here
		#but good enough for now
		#we'll get defaults below if it doesn't exist
		if SwitchTarget in parsedLine:
			# <devicename>\t<deviceip>
			# extract device name
			targetDevice = parsedLine.split('\t')[0]
	
	if targetDevice == "":
		defaultDevice = XBoxCommand(listDefaultCommand)[0]
		targetDevice = defaultDevice.split('\t')[0]
		
	if len(targetDevice) > 0:
		connectTargetCommand = f"{controlTargetExe} connect --force -t {targetDevice} --timeout 1"
		ExecuteCommand(connectTargetCommand,sys.stdout)


def TestNintendoSwitchProjects(benchmarkFrames, sanitizer_pass):
	errorOccured = False
	shouldWarn = False

	basePath = os.getcwd()

	switchToolsDir = os.environ['NINTENDO_SDK_ROOT'] + '/Tools/CommandLineTools/'
	controlTargetExe = os.path.join(switchToolsDir, "ControlTarget.exe")
	runOnTargetExe = os.path.join(switchToolsDir, "RunOnTarget.exe")
	dumpDirectory = os.path.join(str(Path.home()), "PyBuildSwitchDumps")

	#if stack trace dumping fails later on,
	#we don't want to mislead whoever is reading the logs
	#with unrelated data from a previous run
	shutil.rmtree(dumpDirectory, ignore_errors=True)
	os.makedirs(dumpDirectory, exist_ok=True)

	config = "Debug" if (sanitizer_pass or arguments.rundebug) else "Release"

	#get paths for exe in Loose folder
	if config == "Release":
		executableType = "nsp"
		isDirectory = False
	else:
		executableType = "nspd"
		isDirectory = True

	projects = GetFilesPathByExtension("./Switch/Examples_3",executableType,isDirectory)
	fileList = []

	for proj in projects:
		if "NX_VS2019" in proj and config in proj:
			fileList.append(proj)
	
	NXConnectToTarget()
	#Launch the deployed apps
	for proj in fileList:

		filename = proj.split(os.path.sep)[-1]

		if not ShouldRunStep(filename):
			continue

		readLogProc = subprocess.Popen([controlTargetExe, "read-log"], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, universal_newlines=True)

		screenshotTestingPassed = True
		fslAnalysisTestingPassed = True

		#Get Contents Dir as this where we output stuff
		outputDir = os.path.dirname(os.path.dirname(proj))+f"{os.path.sep}Contents"
		appName = os.path.splitext(os.path.basename(proj))[0]

		command = runOnTargetExe + ' "'+proj+'"'
		command +=' --failure-timeout '+str(maxIdleTime)+' --pattern-failure-exit "Assert|Break|Panic|Halt|Fatal|GpuCoreDumper"' + f' -- "{dumpDirectory}"'
		if benchmarkFrames > 0:
			command += f' -b {benchmarkFrames}'
		if "Debug" in proj:
			filename = "Debug_"+filename
		else:
			filename = "Release_"+filename

		retCode = ExecuteTest(command, filename, False, check_ub_error=True)

		command = [controlTargetExe, "terminate"]
		ExecuteCommand(command, None)
		if retCode != 0:
			#might be needed if we have to force terminate and call reset
			#seems to sometimes hang
			NXConnectToTarget()
			command = [controlTargetExe, "reset"]
			ExecuteCommand(command, None)
			errorOccured = True

		try:
			log = str(readLogProc.communicate(timeout=5)[0])
		except subprocess.TimeoutExpired:
			readLogProc.kill()
			log = str(readLogProc.communicate()[0])

		print(log)

		# Test screenshots
		if not sanitizer_pass:
			#strip ./ from path
			utPath = outputDir
			utPath = utPath.strip('./')
			utPath = utPath.replace("/", os.sep)
			screenshotTestingPassed = TestScreenshots(basePath, utPath, config, "switch", True, "ReloadShader")
			fslAnalysisTestingPassed = TestFSLAnalysis(basePath, utPath, config, "switch")

		if retCode == 0 and (screenshotTestingPassed == False or fslAnalysisTestingPassed == False):
			reason = ""
			if screenshotTestingPassed == False:
				reason += ", Screenshot testing failed"
			if fslAnalysisTestingPassed == False:
				reason += ", FSL analysis testing failed"

			shouldWarn = True
			lastSuccess = successfulTests.pop()
			failedTests.append({'name':lastSuccess['name'], 'gpu':lastSuccess['gpu'], 'reason':reason, 'time':lastSuccess['time']})

		if retCode != 0:
			try:
				print("***\nStack Trace\n***")
				nssPath = proj.rsplit(".", 1)[0] + ".nss"
				nssPath = os.path.abspath(nssPath)
				addr2line = os.path.join(os.environ['NINTENDO_SDK_ROOT'], 'Compilers/NX/nx/aarch64/bin/aarch64-nintendo-nx-elf-addr2line.exe')
				dumpFilePath = os.path.join(dumpDirectory, os.path.basename(proj).rsplit(".", 1)[0] + "_stack_trace.txt")
				with open(os.path.join(dumpFilePath)) as f:
					numLines = int(f.readline())
					for _ in range(numLines):
						offset = f.readline().strip()
						args = [addr2line, "-a", "-f", "-C", "-i", "-p", "-e", f"{nssPath}", offset]
						#print(" ".join(args))
						subprocess.run(args)
				print("\n\n")
			except Exception as e:
				print(f"Failed to print stack trace due to {e}")
		elif benchmarkFrames > 0:
				benchmarkData = RecordBenchmarkFilePath("Switch", appName, outputDir)
				print(benchmarkData)

	if errorOccured == True:
		return RET_CODE_CRITICAL_ERROR
	elif shouldWarn == True:
		return RET_CODE_SCREENSHOT_TEST_FAILED
	else:
		return RET_CODE_NORMAL

def TestOrbisProjects(benchmarkFrames, sanitizer_pass):
	errorOccured = False
	shouldWarn = False

	basePath = os.getcwd()

	FNULL = open(os.devnull, 'w')

	orbis_server = ET.parse(os.environ["LOCALAPPDATA"] + "/SCE/ORTM/Server.xml")
	cache_data = orbis_server.getroot().find("Cache").find("CacheData")

	target_ip = ""
	for target_item in cache_data.findall("item"):
		default = target_item.find("Default")
		if default.text == "1":
			target_ip = target_item.find("Host").text
			break

	#get paths for exe in Loose folder
	projects = GetFilesPathByExtension("PS4/Examples_3","elf",False)
	# Remote editor
	projects.extend(GetFilesPathByExtension("PS4/Common_3/Tools/RemoteServer", "elf", False))
	fileList = []
	errorOccured = False

	config = "Debug" if (sanitizer_pass or arguments.rundebug) else "Release"

	for proj in projects:
		if "PS4_VS2019" in proj and config in proj :
			fileList.append(proj)

	for filename in fileList:
		screenshotTestingPassed = True
		fslAnalysisTestingPassed = True
		logCheckPassed = True
        
		workingDir = os.path.dirname(filename)
		appName = os.path.splitext(os.path.basename(filename))[0]
		if not ShouldRunStep(appName):
			continue
		
		startTime = time.time() - 1.0 # Account for percision error
		memleakFile = os.path.join(workingDir, appName + ".memleaks")
		logFilePath = os.path.join(workingDir, appName + ".log")
		# delete the memory leak file before execute the app
		if os.path.exists(memleakFile):
			os.remove(memleakFile)

		command = ["orbis-run.exe", "/elf", filename]

		if sanitizer_pass:
			command.append("UBSAN_OPTIONS=ps4_break_on_error=true")

		if benchmarkFrames > 0:
			command.append("-b")
			command.append(f"{benchmarkFrames}")

		retCode = ExecuteTest(command, appName, False)

		utPath = workingDir
		utPath = utPath.replace("/",os.sep)

		logFileData = ""
		if not arguments.printsteps:
			logStr = tryReadLog(logFilePath)
			if logStr:
				print(logStr)
				logCheckPassed = checkLogStr(logStr, startTime, True)

		if retCode != 0:
			processIdBegin = logFileData.find("Process ID: ")
			if processIdBegin >= 0:
				processIdStr = logFileData[processIdBegin + 12:processIdBegin + 20]
				processId = int(processIdStr, base=16)

				# Find the most recent orbisdmp file that matches process id
				coredumpRoot = os.path.join("O:\\", target_ip, "data", "sce_coredumps")
				coredumpDirectories = [d for d in os.listdir(coredumpRoot) if os.path.isdir(os.path.join(coredumpRoot, d))]
				coredumpDirectories.sort(key=lambda x: int(x[len(x) - 10:], 16) if '0x' in x[len(x) - 10:] else int(x[len(x) - 10:]), reverse=True)
				latestCoredumpDirectories = coredumpDirectories[:5]
				targetDumpFile = None
				for d in latestCoredumpDirectories:
					dumpFiles = list(Path(os.path.join(coredumpRoot, d)).glob("*.orbisdmp"))
					if len(dumpFiles) > 0:
						dumpFile = dumpFiles[0]
						dumpProcessId = int(dumpFile.name[23:31], base=16)
						if processId == dumpProcessId:
							targetDumpFile = dumpFile
							break

				# Analyze coredump
				if targetDumpFile != None:
					print("\n***\nCrash Log\n***\n")
					print(f"Dump file path: {targetDumpFile}")
					try:
						tempScriptFilename = "orbis_coreview_temp_script.txt"
						with open(tempScriptFilename, "w+") as f:
							f.write(f'corefile load "{str(targetDumpFile.absolute())}"\n')
							f.write("thread list\n")
							f.write("process analysis\n")
							f.write("stack list\n")
							f.write(".quit")
						coreviewPath = os.path.join(os.environ["SCE_ROOT_DIR"], "ORBIS", "Tools", "Debugger", "bin", "x64", "orbis-coreview.exe")
						coreviewResult = subprocess.run([coreviewPath, "--nologo", "--script", tempScriptFilename], capture_output=True)
						crashLog = coreviewResult.stdout
						crashLog = crashLog.decode(encoding='utf-16')
						print(crashLog)
						os.remove(tempScriptFilename)
					except Exception as e:
						print(f"Failed write a temporary coreview script file due to {e}")
				else:
					print("Couldn't find core dump file")

			errorOccured = True
		elif benchmarkFrames > 0:
				benchmarkData = RecordBenchmarkFilePath("Orbis", appName, workingDir)
				print(benchmarkData)

		# Test screenshots
		if not sanitizer_pass:
			screenshotTestingPassed = TestScreenshots(basePath, utPath, config, "orbis", True, "ReloadShader")
			fslAnalysisTestingPassed = TestFSLAnalysis(basePath, utPath, config, "orbis")

		leaksDetected = FindMemoryLeaks(memleakFile)
		if retCode == 0 and (leaksDetected == True or screenshotTestingPassed == False or logCheckPassed == False or fslAnalysisTestingPassed == False):
			reason = ""
			if leaksDetected == True:
				reason += "Memory Leaks"
			if screenshotTestingPassed == False:
				reason += ", Screenshot testing failed"
			if fslAnalysisTestingPassed == False:
				reason += ", FSL analysis testing failed"
			if logCheckPassed == False:
				reason += ", Log file is outdated"
            
			if not screenshotTestingPassed or not fslAnalysisTestingPassed:
				shouldWarn = True

			lastSuccess = successfulTests.pop()
			failedTests.append({'name':lastSuccess['name'], 'gpu':lastSuccess['gpu'], 'reason':reason, 'time':lastSuccess['time']})
			errorOccured = leaksDetected or logCheckPassed == False

	if errorOccured == True:
		return RET_CODE_CRITICAL_ERROR
	elif shouldWarn == True:
		return RET_CODE_SCREENSHOT_TEST_FAILED
	else:
		return RET_CODE_NORMAL

def TestProsperoProjects(benchmarkFrames, sanitizer_pass):
	errorOccured = False
	shouldWarn = False

	basePath = os.getcwd()

	FNULL = open(os.devnull, 'w')

	#get paths for exe in Loose folder
	projects = GetFilesPathByExtension("Prospero/Examples_3","elf",False)
	# Remote editor
	projects.extend(GetFilesPathByExtension("Prospero/Common_3/Tools/RemoteServer", "elf", False))

	fileList = []
	errorOccured = False

	config = "Debug" if (sanitizer_pass or arguments.rundebug) else "Release"

	for proj in projects:
		if "Prospero_VS2019" in proj and config in proj :
			fileList.append(proj)

	for filename in fileList:
		screenshotTestingPassed = True
		fslAnalysisTestingPassed = True
		logCheckPassed = True

		workingDir = os.path.dirname(filename)
		appName = os.path.splitext(os.path.basename(filename))[0]
		if not ShouldRunStep(appName):
			continue
		
		startTime = time.time() - 1.0 # Account for percision error
		memleakFile = os.path.join(workingDir, appName + ".memleaks")
		logFilePath = os.path.join(workingDir, appName + ".log")
		elfName = appName + ".elf"
		dumpDir = os.path.join(workingDir, "coredump")
		# delete the memory leak file before execute the app
		if os.path.exists(memleakFile):
			os.remove(memleakFile)
		elfArg = "/elf \"" + filename + "\""
		command = "prospero-run.exe /debug " + elfArg
		if benchmarkFrames > 0:
			command += f" -b {benchmarkFrames}"
		retCode = ExecuteTest(command, appName, False)

		#test screenshots
		utPath = workingDir
		utPath = utPath.replace("/",os.sep)

		if not arguments.printsteps:
			logStr = tryReadLog(logFilePath)
			if logStr:
				print(logStr)
				logCheckPassed = checkLogStr(logStr, startTime, True)
		if not sanitizer_pass:
			screenshotTestingPassed = TestScreenshots(basePath, utPath, config, "prospero", True, "ReloadShader")
			fslAnalysisTestingPassed = TestFSLAnalysis(basePath, utPath, config, "prospero")

		leaksDetected = FindMemoryLeaks(memleakFile)
		if retCode == 0 and (leaksDetected == True or screenshotTestingPassed == False or logCheckPassed == False or fslAnalysisTestingPassed == False):
			reason = ""
			if leaksDetected == True:
				reason += "Memory Leaks"
			if screenshotTestingPassed == False:
				reason += ", Screenshot testing failed"
			if fslAnalysisTestingPassed == False:
				reason += ", FSL analysis testing failed"
			if logCheckPassed == False:
				reason += ", Log file is outdated"
			if not screenshotTestingPassed or not fslAnalysisTestingPassed:
				shouldWarn = True

			lastSuccess = successfulTests.pop()
			failedTests.append({'name':lastSuccess['name'], 'gpu':lastSuccess['gpu'], 'reason':reason, 'time':lastSuccess['time']})
			errorOccured = leaksDetected or logCheckPassed == False

		if retCode != 0:
			if not os.path.exists(dumpDir):
				os.mkdir(dumpDir)
			processDmpCmd = [ "prospero-ctrl", "process-dump", "trigger", elfName, dumpDir, "FULL" ]
			ExecuteCommand(processDmpCmd, None)
			targetDumpFile = None
			dumpFiles = list(Path(dumpDir).glob("*.prosperodmp"))
			if len(dumpFiles) > 0:
				dumpFile = dumpFiles[0]
				targetDumpFile = dumpFile

			# Analyze coredump
			if targetDumpFile != None:
				print("\n***\nCrash Log\n***\n")
				print(f"Dump file path: {targetDumpFile}")
				try:
					tempScriptFilename = "prospero_coreview_temp_script.txt"
					with open(tempScriptFilename, "w+") as f:
						f.write(f'corefile load "{str(targetDumpFile.absolute())}"\n')
						f.write("thread list\n")
						f.write("process analysis\n")
						f.write("stack list\n")
						f.write(".quit")
					coreviewPath = os.path.join(os.environ["SCE_ROOT_DIR"], "Prospero", "Tools", "Debugger", "bin", "x64", "prospero-coreview.exe")
					coreviewResult = subprocess.run([coreviewPath, "--nologo", "--script", tempScriptFilename], capture_output=True)
					crashLog = coreviewResult.stdout
					crashLog = crashLog.decode(encoding='utf-16')
					print(crashLog)
					os.remove(tempScriptFilename)
				except Exception as e:
					print(f"Failed write a temporary coreview script file due to {e}")
			else:
				print("Couldn't find core dump file")

			processKillCmd = [ "prospero-ctrl", "process", "kill", "/process:" + elfName ]
			ExecuteCommand(processKillCmd, None)

			errorOccured = True
		elif benchmarkFrames > 0:
				benchmarkData = RecordBenchmarkFilePath("Prospero", appName, workingDir)
				print(benchmarkData)

	if errorOccured == True:
		return RET_CODE_CRITICAL_ERROR
	elif shouldWarn == True:
		return RET_CODE_SCREENSHOT_TEST_FAILED
	else:
		return RET_CODE_NORMAL

class AndroidTester:
	APPIUM_SERVER_URL = 'http://localhost:4723'
	UNIT_TEST_NAME = None

	def __init__(self, unitTestName):
		self.UNIT_TEST_NAME = unitTestName
		self.PACKAGE_NAME = f'com.forge.unittest.{self.UNIT_TEST_NAME}'

	def __FindPID(self, logcat) -> int:
		# Find the ActivityManager Start Proc message, which contains the PID
		launchPattern = rf"ActivityManager: Start proc (\d+):{self.PACKAGE_NAME}"

		for entry in logcat:
			msg = entry['message']
			result = re.search(launchPattern, msg)
			if result:
				return int(result.group(1))

		return 0

	def __EnsureExitCode0(self, logcat, pid:int) -> bool:
		# Find the process termination message from Zygote that has the app exit code
		msgBase:str = f'Zygote  : Process {pid} exited'
		msgSuccess:str = f'{msgBase} cleanly (0)'

		for entry in logcat:
			msg = entry['message']
			if msgBase in msg:
				if msgSuccess in msg:
					print(msgSuccess)
					return True # Exit code 0

				raise Exception(f'FAILURE of {self.UNIT_TEST_NAME}: {msg}')

		# Didn't find the "Process exited" message in this set of logcat messages
		return False

	def __EnsureGracefulExitMsg(self, logcat) -> None:
		gracefulMsg:str = "The-Forge: Success terminating application"
		for line in logcat:
			msg = line['message']
			if gracefulMsg in msg:
				return True

		# Didn't find "Success terminating application" in this set of logcat messages
		return False

	def __PullFolderTo(self, driver, folderToPull:str, targetDir:str) -> None:
		pulledZip64 = driver.pull_folder(folderToPull)
		pulledZip = base64.b64decode(pulledZip64)
		pulledZipFileObj = io.BytesIO(pulledZip)
		zip = zipfile.ZipFile(pulledZipFileObj)
		zip.extractall(Path(targetDir).absolute())

	def Run(self, args:str, quest = False):
		if not quest and arguments.fslanalysisonly:
			return

		from appium import webdriver
		from selenium.webdriver.support.ui import WebDriverWait

		capabilities = {
			'platformName': 'Android',
			'automationName': 'uiautomator2',
			'deviceName': 'Android',
			'app': str(Path(f'{self.UNIT_TEST_NAME}.apk').resolve()),
			'allowTestPackages': True,
			'enforceAppInstall': True,
			'appium:appWaitForLaunch': False,  # Some unsupported UTs instantly close (visbuf) which makes appium think they never started
			'appium:clearDeviceLogsOnStart': True,
			'appium:optionalIntentArguments': args,
			'language': 'en',
			'locale': 'US'
		}

		print(f'Installing and launching {self.UNIT_TEST_NAME}...')
		driver = None
		logcatOutput = []
		try:
			print(f'Starting appium')
			driver = webdriver.Remote(self.APPIUM_SERVER_URL, capabilities)

			if not quest:
				print(f'Starting screen recording')
				driver.start_recording_screen()

			print(f'Waiting for {self.PACKAGE_NAME} to launch...')
			MAX_WAIT_TIME = 60
			pid = 0
			def waitLaunchFunc(s) -> bool:
				nonlocal logcatOutput
				nonlocal pid
				nonlocal self
				newLogcatOutput = driver.get_log('logcat')
				logcatOutput += newLogcatOutput
				pid = self.__FindPID(newLogcatOutput)
				return pid != 0
			WebDriverWait(driver, timeout=MAX_WAIT_TIME, poll_frequency=5).until(waitLaunchFunc,
				f'Timed out after waiting {MAX_WAIT_TIME} seconds for {self.PACKAGE_NAME} to open!')

			print(f'{self.PACKAGE_NAME} PID = {pid}')

			MAX_WAIT_TIME = arguments.timeout
			print(f'Waiting up to {MAX_WAIT_TIME} seconds for {self.PACKAGE_NAME} to close...')
			def waitExitCode(s) -> bool:
				nonlocal logcatOutput
				nonlocal pid
				nonlocal self
				newLogcatOutput = driver.get_log('logcat')
				logcatOutput += newLogcatOutput
				return self.__EnsureExitCode0(logcatOutput, pid)
			WebDriverWait(driver, timeout=MAX_WAIT_TIME, poll_frequency=1).until(waitExitCode,
				f'Timed out after waiting {MAX_WAIT_TIME} seconds for {self.PACKAGE_NAME} exit code to show up in logcat!')

			print(f'Waiting for {self.PACKAGE_NAME} to print the graceful exit message...')
			MAX_WAIT_TIME = 10
			def waitGracefulExitMessage(s) -> bool:
				nonlocal logcatOutput
				nonlocal self
				newLogcatOutput = driver.get_log('logcat')
				logcatOutput += newLogcatOutput
				return self.__EnsureGracefulExitMsg(logcatOutput)
			WebDriverWait(driver, timeout=MAX_WAIT_TIME, poll_frequency=1).until(waitGracefulExitMessage,
				f'Timed out after waiting {MAX_WAIT_TIME} seconds for {self.PACKAGE_NAME} to print the graceful exit message to logcat!')
		finally:
			if driver:
				try:
					print('Grabbing memleaks/applog files from /sdcard/...')
					self.__PullFolderTo(driver, f'/sdcard/Android/data/{self.PACKAGE_NAME}.release/files', f'.')
					print('  Files found.')
				except Exception as e:
					print(f'\n/sdcard/ exception:\n{e}\n')
				finally:
					print('Stopping data captures...')

					if not quest:
						recordResult64 = driver.stop_recording_screen()
						print('Saving recording...')
						with open(f'{self.UNIT_TEST_NAME}.mp4','wb+') as f:
							f.write(base64.b64decode(recordResult64))

					logcatOutput += driver.get_log('logcat')
					print('Saving logcat...')
					logcatFileName = f'{self.UNIT_TEST_NAME}.logcat'
					logcatFileValid = False
					with open(logcatFileName,'wb+') as f:
						for line in logcatOutput:
							msg = str(line['message'])
							if "debug   :" in msg.lower():
								split = re.split("debug   :", msg, flags=re.IGNORECASE)
								print(split[1])
							f.write((msg + '\n').encode('utf8'))
							logcatFileValid = True

					print('Quitting driver...')
					if not quest: #Cannot 'lock' the quest screen. Skipping this step
						driver.lock()
					driver.quit()

					# ndk-stack is not a real executable, so we start cmd.exe to run it to emulate terminal behavior
					if logcatFileValid == True:
						print("Printing clean stack trace:")
						ndkStackPath = os.environ["ANDROID_NDK"] + "\\prebuilt\\windows-x86_64\\bin\\ndk-stack"
						ndkStackCommand = [ "cmd.exe", "/C", ndkStackPath, "-sym", "..\\Intermediate\\arm64-v8a", "-dump", logcatFileName ]
						subprocess.run(ndkStackCommand, check=True)
					else:
						print("Can't print a stack trace because the logcat file is missing or empty")

	def RunBrowserStackTest(self, bStackAndroidPythonFile, phoneListFile, testArgs=""):
		if arguments.fslanalysisonly:
			path = os.getcwd()
			projName = "The-Forge"
			if "Custom-Middleware" in path:
				projName = "Custom-Middleware"
			basePath, utPath = path.split(projName)
			basePath = os.path.join(basePath, "The-Forge")
			utPath = os.path.join(utPath, "files")
			utPath = utPath[1:]

			fslAnalysisTestingPassed = TestFSLAnalysis(basePath, self.UNIT_TEST_NAME, "Release", "android")
			return (0 if fslAnalysisTestingPassed else RET_CODE_WARNING, False, 0, 0, 0 if fslAnalysisTestingPassed else 1)
		
		bstackYaml, phoneCount = MakeBrowserStackYaml("android", "apk", self.UNIT_TEST_NAME, phoneListFile)

		if phoneCount <= 0:
			print("No Android phones provided to perform testing on Browserstack, skipping test step.")
			return

		with open('browserstack.yml','wt') as f:
			f.write(bstackYaml)

		with open('android_test.args', 'wt') as f:
			f.write(testArgs)

		os.environ['BS_TRIGGER_TYPE'] = arguments.bstriggertype

		startTime = time.time()

		print("Running BrowserStack test:")
		browserStackCommand = [ "cmd.exe", "/C", "browserstack-sdk", "python", bStackAndroidPythonFile ]
		retVal = ExecuteCommand(browserStackCommand, sys.stdout)

		elapsedTime = time.time() - startTime
		checkTestResult = CheckTest(retVal, self.UNIT_TEST_NAME, "BrowserStack Android", False, False, elapsedTime)

		if retVal[0] == -1:
			# Browserstack failed to run across the board, no need to try screenshot testing
			print("BrowserStack failed to run!")
			return (RET_CODE_CRITICAL_ERROR, False, False)

		error = False
		warning = False
		errLeak = False
		numCrashed = 0
		numUnsupported = 0
		numFailed = 0

		print("")
		print("Showing results for tests in: " + os.getcwd())
		print("")

		numDirsExpected = bstackYaml.count("- platformName")
		dirs = FindFolderPathByName("./", "bs_res_*")
		numFound = len(dirs)

		if numFound < numDirsExpected:
			print(f"A test dir is missing! Only {numFound} out of {numDirsExpected} found, those being: {dirs}")
			error = True

		cwd = os.getcwd()
		cwdList = cwd.split(os.sep)

		for dir in dirs:
			trimmedDir = dir.strip('./').split(os.sep)
			absDir = os.sep.join(cwdList + trimmedDir)
			os.chdir(absDir)

			phoneDirName = trimmedDir[0]
			phoneName = phoneDirName.removeprefix("bs_res_").replace('_', ' ')
			print(f'--- {phoneName} ---')

			crashed = False
			errFiles = GetFilesPathByExtension("./", "err", False, 1)
			if len(errFiles) > 0:
				crashed = True
				numCrashed += 1

			statusFiles = GetFilesPathByExtension("./", "status", False)
			testFailed = False
			for statusFile in statusFiles:
				if (self.UNIT_TEST_NAME in statusFile):
					with open(statusFile) as sFile:
						bsStatus = sFile.read().lower()
						print("Browserstack test execution status: ", bsStatus)
						if "warning" in bsStatus:
							warning = True
						elif "error" in bsStatus:
							testFailed = True
							numFailed += 1

			if testFailed and checkTestResult == 0:
				failedTests.append({ "reason" : "Browserstack test failed.", **successfulTests.pop()})

			#get log file to extract actuall app name unrelated to apk name.
			logFiles = GetFilesPathByExtension("./files", "log", False, 1)
			appName = self.UNIT_TEST_NAME
			if len(logFiles) > 0:
				logFilePath = logFiles[0]
				#remove extension and get base name of path (everything to left of last // gets remoed)
				appName = os.path.basename(os.path.normpath(logFilePath.split('.log')[0]))
			
			logcatStr = tryReadLog(f'{self.UNIT_TEST_NAME}.logcat')
			logStr = tryReadLog(f'files/{appName}.log')

			isUnsupported = False
			gpuName = "<gpu unknown>"
			if logStr:
				gpuName = GetGPUNameFromLog(logStr)
				print("gpu: " + gpuName)
				if GetAppUnsupportedFromLog(logStr):
					isUnsupported = True
					numUnsupported += 1
			
			if logcatStr:
				print('Logcat logs:')
				# Long strings can get truncated sometimes depending on the shell
				for line in logcatStr.splitlines():
					print(line)
			elif logStr:
				print(f"Couldn't open {self.UNIT_TEST_NAME}.logcat.")
				print(f'App logs:')
				# Long strings can get truncated sometimes depending on the shell
				for line in logStr.splitlines():
					print(line)

			memleakFiles = GetFilesPathByExtension("./files", "memleaks", False, 1)
			leaksDetected = False
			if len(memleakFiles) > 0:
				leaksDetected = FindMemoryLeaks(memleakFiles[0])
				if leaksDetected:
					errLeak = True

			if (leaksDetected == True or isUnsupported or crashed or testFailed):
				reason = ""
				if leaksDetected == True:
					reason += "Memory Leaks"
				if isUnsupported:
					reason += ", Application unsupported"
				if crashed:
					reason += ", Application crashed"
				if testFailed:
					reason += ", Browserstack Test failed"

				failedTests.append({'name': "[browserstack] " + phoneName, 'gpu': gpuName, 'reason': reason, 'time': elapsedTime / len(dirs)})

			print()
			print('==============================================')
			print()

		os.chdir(cwd)

		print('**********************************************')
		print()
		return (RET_CODE_CRITICAL_ERROR if error else (RET_CODE_WARNING if warning else RET_CODE_NORMAL), errLeak, numUnsupported, numCrashed, numFailed)

def TestAndroidProjects(benchmarkFrames, quest, browserstackTesting = False):
	errorOccured = False
	shouldWarn = False

	solutionPath = "./Examples_3/Unit_Tests/Android_VS2019" if not quest else "./Examples_3/Unit_Tests/Quest_VS2019"
	solutionDir = "Android_VS2019" if not quest else "Quest_VS2019"

	projects = GetFilesPathByExtension(solutionPath,"apk",False)
	if (browserstackTesting == False and arguments.fslanalysisonly == False):
		projects.extend(GetFilesPathByExtension("../Remote-Editor/", "apk", False))

	vb_solutionPath = f"./Examples_3/Visibility_Buffer/{solutionDir}"
	projects += GetFilesPathByExtension(vb_solutionPath,"apk",False)

	ephemeris_solutionPath = f"../Custom-Middleware/Examples_3/Ephemeris/{solutionDir}"
	projects += GetFilesPathByExtension(ephemeris_solutionPath,"apk",False)

	if not quest:
		vb2_solutionPath = "./Examples_3/Visibility_Buffer2/Android_VS2019"
		projects += GetFilesPathByExtension(vb2_solutionPath,"apk",False)
		rtgi_solutionPath = "../Custom-Middleware/Examples_3/RTGI/Android_VS2019"
		projects += GetFilesPathByExtension(rtgi_solutionPath,"apk",False)
		PixelPuzzle_2_solutionPath = "../Custom-Middleware/Examples_3/PixelPuzzle_2/Android_VS2019"
		projects += GetFilesPathByExtension(PixelPuzzle_2_solutionPath,"apk",False)

	fileList = []

	config = "Release" if not arguments.rundebug else "Debug"
	for proj in projects:
		if solutionDir in proj and "Packaging" not in proj and "intermediates" not in proj.lower():
			if config in proj:
				if arguments.printsteps:
					print(f'\tAndroid: Found "{proj}"', file=sys.stderr)
				fileList.append(proj)

	for proj in fileList:
		leaksDetected = False

		basePath = os.getcwd()

		#get current path for sln file
		#strip ./ from path and replace it with os separator (excluding ../ for Custom-Middleware projects)
		#replace / by the os separator in case we need // or \\
		rootPath = os.getcwd() + os.sep + (proj.removeprefix("./") if proj.startswith("./") else proj)
		rootPath = rootPath.replace("/",os.sep)
		#need to get root folder of path by stripping the filename from path
		rootPath = rootPath.split(os.sep)[0:-1]
		rootPath = os.sep.join(rootPath)

		apkName = proj.split(os.sep)[-1]
		filenameNoExt = apkName.split('.')[0]
		if not ShouldRunStep(filenameNoExt):
			continue

		#save root directory where python is executed from
		currDir = os.getcwd()

		#change working directory to sln file
		os.chdir(rootPath)

		testArgs = ""
		if benchmarkFrames > 0:
			testArgs = f'{testArgs} -e -b {benchmarkFrames}'

		retCode = 0

		if browserstackTesting:
			browserStackFolder = currDir + os.sep + 'Jenkins' + os.sep + "BrowserStack" + os.sep
			bStackAndroidPythonPath = browserStackFolder + 'PyBrowserstackAndroid.py'
			phoneListFile = browserStackFolder + 'test_list.txt'
			# Output will be stored in <apk folder>\browserstack_results\
			try:
				retCode, leaksDetected, numUnsupported, numCrashed, numFailed = AndroidTester(filenameNoExt).RunBrowserStackTest(bStackAndroidPythonPath, phoneListFile, testArgs)

				if retCode != RET_CODE_CRITICAL_ERROR:
					if leaksDetected:
						errorOccured = True
					if numUnsupported:
						errorOccured = True
					if numCrashed:
						errorOccured = True
					if numFailed:
						errorOccured = True

				if retCode == RET_CODE_WARNING:
					shouldWarn = True
				elif retCode == RET_CODE_CRITICAL_ERROR:
					errorOccured = True

			except Exception as e:
				print(f'Exception thrown during Browserstack Android testing of {filenameNoExt}')
				print(e)
				errorOccured = True
		else:
			startTime = time.time()
			try:
				if quest:
					SetupQuestForTesting()

				AndroidTester(filenameNoExt).Run(testArgs, quest)
				successfulTests.append({'name':filenameNoExt, 'gpu':"", 'time':time.time() - startTime})
			except Exception as e:
				print(f'Exception thrown during Android testing of {filenameNoExt}')
				print(e)
				failedTests.append({'name':filenameNoExt, 'gpu':"", 'reason':str(e), 'time':time.time() - startTime})
				retCode = 1

			if quest:
				CleanupQuestForTesting()
			logCheckPassed = True
			#get log file to extract actuall app name unrelated to apk name.
			logFiles = GetFilesPathByExtension("./files", "log", False, 1)
			appName = filenameNoExt
			if len(logFiles) > 0:
				logFilePath = logFiles[0]
				#remove extension and get base name of path (everything to left of last // gets remoed)
				appName = os.path.basename(os.path.normpath(logFilePath.split('.log')[0]))
			
			try:
				print('\nAPP LOG:\n')
				appLogText = Path(f'files/{appName}.log').read_text()
				if not browserstackTesting:
					logCheckPassed = checkLogStr(appLogText, startTime, True)
				print(appLogText)
			except Exception as e:
				print(f'Failed to print app log: {e}')

			#strip ./ from path and replace it with os separator (excluding ../ for Custom-Middleware projects)
			utPath = os.path.dirname(proj)
			utPath = os.path.join(utPath, "files")
			utPath = utPath.removeprefix("./") if utPath.startswith("./") else utPath
			utPath = utPath.replace("/",os.sep)

			config = "Release" if "Release" in proj else "Debug"

			device = 'android'
			if quest:
				device = 'quest'

			screenshotTestingPassed = TestScreenshots(basePath, utPath, config, device, True, "ReloadShader")
			fslAnalysisTestingPassed = TestFSLAnalysis(basePath, utPath, config, device)

			if retCode == 0:
				#get log file to extract actuall app name unrelated to apk name.
				logFiles = GetFilesPathByExtension("./files", "log", False, 1)
				appName = filenameNoExt
				if len(logFiles) > 0:
					logFilePath = logFiles[0]
					#remove extension and get base name of path (everything to left of last // gets remoed)
					appName = os.path.basename(os.path.normpath(logFilePath.split('.log')[0]))				
				#get memleak file
				memleakFiles = GetFilesPathByExtension("./files", "memleaks", False, 1)
				if len(memleakFiles) > 0:
					memleakFile = memleakFiles[0]
					leaksDetected = FindMemoryLeaks(memleakFile)
				else:
					print("Couldn't find mem leak file")
				
				if (leaksDetected == True or screenshotTestingPassed == False or logCheckPassed == False or fslAnalysisTestingPassed == False):
					reason = ""
					if leaksDetected == True:
						reason += "Memory Leaks"
					if screenshotTestingPassed == False:
						reason += ", Screenshot testing failed"
					if fslAnalysisTestingPassed == False:
						reason += ", FSL analysis testing failed"
					if logCheckPassed == False:
						reason += ", Log file is outdated"
					
					if not screenshotTestingPassed or not fslAnalysisTestingPassed:
						shouldWarn = True

					lastSuccess = successfulTests.pop()
					failedTests.append({'name':lastSuccess['name'], 'gpu':lastSuccess['gpu'], 'reason':reason, 'time':lastSuccess['time']})
					retCode = 1 if (leaksDetected or logCheckPassed == False) else 0
				print()

				benchmarkData = RecordBenchmarkFilePath("Android", appName, "./files")
				print(benchmarkData)

			if retCode != 0:
				print("Error while running " + filenameNoExt)
				errorOccured = True

		print()
		print('==============================================')
		print()

		os.chdir(currDir)

	if errorOccured == True:
		return RET_CODE_CRITICAL_ERROR
	elif shouldWarn == True:
		return RET_CODE_SCREENSHOT_TEST_FAILED if not browserstackTesting else RET_CODE_WARNING
	else:
		return RET_CODE_NORMAL

QUEST_STATIC_IP_PORT = "192.168.0.150:5555"
QUEST_STORE_PIN = "PIN:s:1234"
def SetupQuestForTesting():
	print(f" -- Setup Quest for testing --")
	adb_connect_command = ["adb", "connect", QUEST_STATIC_IP_PORT]
	subprocess.run(adb_connect_command)
	print(f"Set properties required for testing")
	set_property_command = [ "adb", "shell", "content", "call", "--uri", "content://com.oculus.rc",
							"--method", "SET_PROPERTY", "--extra", "disable_guardian:b:true",
							"--extra", "disable_dialogs:b:true", "--extra", "disable_autosleep:b:true",
							"--extra", QUEST_STORE_PIN]
	subprocess.run(set_property_command)
	print(f"Trigger the proximity sensor to enable display")
	proximty_off_command = ["adb", "shell", "am", "broadcast", "-a", "com.oculus.vrpowermanager.prox_close"]
	subprocess.run(proximty_off_command)

def CleanupQuestForTesting():
	print(f" -- Cleanup Quest after testing --")
	print(f"Trigger the proximity sensor to disable the display")
	proximty_off_command = ["adb", "shell", "am", "broadcast", "-a", "com.oculus.vrpowermanager.prox_far"]
	subprocess.run(proximty_off_command)


#this needs the JAVA_HOME environment variable set up correctly
def BuildAndroidProjects(skipDebug, skipRelease, printMSBuild, quest):
	if arguments.bsonly and not arguments.bsparams:
		browserStackFolder = os.getcwd() + os.sep + 'Jenkins' + os.sep + "BrowserStack" + os.sep
		phoneListFile = browserStackFolder + 'test_list.txt'
		android_test_cnt = GetBrowserStackFilePhoneCount("android", phoneListFile)
		if android_test_cnt <= 0:
			if not arguments.printsteps:
				print("No Android phones provided while performing solely BrowserStack tests, will skip building for Android devices.")
			return

	errorOccured = False
	msBuildPath = FindMSBuild17()
	androidConfigurations = ["Debug", "Release"]
	androidPlatform = ["Android-arm64-v8a"] # We don't test ARM platform

	if skipDebug:
		androidConfigurations.remove("Debug")

	if skipRelease:
		androidConfigurations.remove("Release")

	if msBuildPath == "":
		print("Could not find MSBuild 17, Is Visual Studio 17 installed ?")
		sys.exit(-1)

	solutionPath = "./Examples_3/Unit_Tests/Android_VS2019" if not quest else "./Examples_3/Unit_Tests/Quest_VS2019"
	platformName = "Android" if not quest else "Quest"

	projects = GetFilesPathByExtension("./Jenkins/","buildproj",False)
	fileList = []
	for proj in projects:
		if platformName in proj:
			if arguments.bsonly and "Remote-Editor" in proj:
				#Avoid adding remote editor buildproj for android while running on browserstack
				continue
			else:
				fileList.append(proj)

	#if MSBuild tasks were not found then parse all projects
	if len(fileList) == 0:
		fileList = GetFilesPathByExtension(solutionPath,"sln",False)
		if not quest:
			vb_solutionPath = "./Examples_3/Visibility_Buffer/Android_VS2019"
			fileList += GetFilesPathByExtension(vb_solutionPath,"sln",False)

	msbuildVerbosity = "/verbosity:minimal"
	msbuildVerbosityClp = "/clp:ErrorsOnly;WarningsOnly;Summary"

	if printMSBuild:
		msbuildVerbosity = "/verbosity:normal"
		msbuildVerbosityClp = "/clp:Summary;PerformanceSummary"

	for proj in fileList:
		#get current path for sln file
		#strip the . from ./ in the path
		#replace / by the os separator in case we need // or \\
		rootPath = os.getcwd() + proj.strip('.')
		rootPath = rootPath.replace("/",os.sep)
		#need to get root folder of path by stripping the filename from path
		rootPath = rootPath.split(os.sep)[0:-1]
		rootPath = os.sep.join(rootPath)

		#save root directory where python is executed from
		currDir = os.getcwd()
		#change working directory to sln file
		os.chdir(rootPath)

		#strip extension
		filename = proj.split(os.sep)[-1]

		retCode = 0
		for platform in androidPlatform:
			if ".sln" in proj:
				for conf in androidConfigurations:
					command = [msBuildPath ,filename,"/p:Configuration="+conf,"/p:Platform=" + platform,"/nr:false",msbuildVerbosityClp,msbuildVerbosity,"/t:Build","/m:1"]
					#print(command)
					if ShouldRunStep(f'{proj}|{platform}|{conf}'):
						retCode = ExecuteBuild(command, filename, conf, platform)
			elif ".buildproj" in proj:
				target = "Build"
				if skipDebug:
					target = "BuildRelease"
				elif skipRelease:
					target = "BuildDebug"
				
				command = [msBuildPath, filename, "/p:Platform=" + platform, "/nr:false",msbuildVerbosityClp,msbuildVerbosity,"/t:" + target,"/m:1"]
				if ShouldRunStep(f'{proj}|{platform}'):
					retCode = ExecuteBuild(command, filename, "All Configurations", platform)

		if retCode != 0:
			errorOccured = True

		os.chdir(currDir)

	if errorOccured == False and ShouldRunStep("ValidateAPKs"):
		# Verify APKs
		print("Validating APKs...")
		apks = GetFilesPathByExtension(solutionPath,"apk",False)
		if not quest:
			vb_solutionPath = "./Examples_3/Visibility_Buffer/Android_VS2019"
			apks += GetFilesPathByExtension(vb_solutionPath,"apk",False)
		for apk in apks:
			apkCmd = [os.environ['ANDROID_SDK_ROOT'] + "/cmdline-tools/latest/bin/apkanalyzer.bat", "apk", "summary", apk]
			retCode = ExecuteCommand(apkCmd, sys.stdout)[0]
			if retCode != 0:
				print("Failed validating " + apk + ", retCode = " + str(retCode))
				errorOccured = True

	if errorOccured == True:
		return -1
	return 0

def FilterSolutionProjects(UT_solution):
	if not ShouldRunStep("FilterSolutionProjects"):
		return

	dependencies_filter = {
		"OS",
		"LuaManager",
		"ozz_animation",
		"ozz_animation_offline",
		"ozz_base",
		"RendererVulkan",   # switch
		"RendererGnm",      # orbis
		"RendererProspero", # prospero
		"SpirvTools"
	}
	build_order = [
		"OS",
		"ozz_base",
		"ozz_animation_offline",
		"ozz_animation",
		"RendererVulkan",   # switch
		"RendererGnm",      # orbis
		"RendererProspero", # prospero
		"Renderer"
	]
	hash_pattern = r"\{\w{8}-\w{4}-\w{4}-\w{4}-\w{12}\}"

	proj_pattern = re.compile(
		r'Project\("' + hash_pattern + r'"\) = "(\w+)", ".+\.vcxproj", "(' + hash_pattern + r')"'
	)
	proj_filter_hash_pattern = re.compile(r'(' + hash_pattern + r')\.(Debug|Release)\|\w+\.B')
	dep_guid_pattern = re.compile(hash_pattern)

	with open(UT_solution) as f:
		sln = f.readlines()
    
    # Map project names to project guids
	proj_guids = {}
	for line in sln:
		m = proj_pattern.search(line)
		if m:
			name, guid = m.group(1), m.group(2)
			if name in sanitizer_UTs or name in dependencies_filter or name in build_order:
				proj_guids[name] = guid

	out_lines = []
	current_project = None
	project_block = []
	deps = []
	in_dep = False

    # Filter out projects not in proj_guids and construct dependency blocks for each project
	for line in sln:
		m = proj_pattern.search(line)
		if m:
			current_project = (m.group(1), m.group(2))
			project_block = [line]
			deps = []
			in_dep = False
			continue

		if current_project:
            # Some projects already have a dependency section
			if "ProjectSection(ProjectDependencies)" in line:
				in_dep = True
				continue
			if in_dep:
				if "EndProjectSection" in line:
					in_dep = False
				else:
					dm = dep_guid_pattern.search(line)
					if dm and dm.group(0) not in deps:
						deps.append(dm.group(0))
				continue
            # When we reach end of project block, construct/reconstruct the dependency block
			if line.strip().startswith("EndProject"):
				name, _ = current_project
				new_dep = None
				if name in build_order:
					idx = build_order.index(name)
					if idx > 0:
						new_dep = proj_guids.get(build_order[idx - 1])
				else:
					new_dep = proj_guids.get(build_order[-1]) if build_order else None
				if new_dep and new_dep not in deps:
					deps.append(new_dep)

				for pl in project_block:
					out_lines.append(pl)
				# If any project dependencies are to be built, then output the dependency block
				if deps and len([g for g in deps if g in proj_guids.values()]) > 0:
					out_lines.append("\tProjectSection(ProjectDependencies) = postProject\n")
					for g in deps:
						# Filter out project dependencies not in proj_guids
						if g in proj_guids.values():
							out_lines.append(f"\t\t{g} = {g}\n")
					out_lines.append("\tEndProjectSection\n")
				out_lines.append(line)
				current_project = None
				continue

			project_block.append(line)
		else:
            # Filter out anything not in proj_guids
			m2 = proj_filter_hash_pattern.search(line)
			if m2 and m2.group(1) not in proj_guids.values():
				continue
			out_lines.append(line)

	with open(UT_solution[:-4] + "_Sanitizer_Pass.sln", "w") as f:
		f.write("".join(out_lines))

def RemoveSanitizerSolution(arguments):
	if not ShouldRunStep("RemoveSanitizersFromSolution"):
		return

	if arguments.orbis:
		solutions = GetFilesPathByExtension("./PS4/Examples_3/Unit_Tests","sln",False)
	elif arguments.prospero:
		solutions = GetFilesPathByExtension("./Prospero/Examples_3/Unit_Tests","sln",False)
	else:
		solutions = GetFilesPathByExtension("./Switch/Examples_3/Unit_Tests","sln",False)

	for sln in solutions:
		if "Sanitizer_Pass" in sln:
			os.remove(sln)

def EnablePreviewAgilitySDKVersion(propsFile):
    with open(propsFile, 'r', encoding='utf-8') as f:
        content = f.read()
    newContent = content.replace('<D3D12AgilitySdkVersion>715</D3D12AgilitySdkVersion>', '<D3D12AgilitySdkVersion>717</D3D12AgilitySdkVersion>')
    if newContent != content:
        with open(propsFile, 'w', encoding='utf-8') as f:
            f.write(newContent)

def BuildNRCProjects(args):
	errorOccured = False
	msBuildPath = FindMSBuild17()
	if msBuildPath == "":
		print("Could not find MSBuild 17, Is Visual Studio 17 installed ?")
		sys.exit(-1)

	pcConfigurations = ["Debug", "Release"]
	pcPlatform = "x64"

	if args.skipdebugbuild:
		pcConfigurations.remove("Debug")

	if args.skipreleasebuild:
		pcConfigurations.remove("Release")

	projects = GetFilesPathByExtension("../Custom-Middleware/Examples_3/NRC/","sln", False)

	fileList = []
	msbuildVerbosity = "/verbosity:minimal"
	msbuildVerbosityClp = "/clp:ErrorsOnly;WarningsOnly;Summary"

	if args.printbuildoutput:
		msbuildVerbosity = "/verbosity:normal"
		msbuildVerbosityClp = "/clp:Summary;PerformanceSummary"
	
	filter_pattern = "^NRC"
	proj_filters = re.compile(filter_pattern)

	for proj in projects:
		match = proj_filters.search(proj)
		if match:
			continue

		fileList.append(proj)

	EnablePreviewAgilitySDKVersion("Examples_3/Build_Props/VS/TF_shared.props")

	for proj in fileList:
		#get current path for sln file
		#strip the . from ./ in the path
		#replace / by the os separator in case we need // or \\
		rootPath = Path(os.getcwd()) / Path(proj)
		rootPath = str(rootPath.resolve())
		rootPath = rootPath.replace("/",os.sep)
		#need to get root folder of path by stripping the filename from path
		rootPath = rootPath.split(os.sep)[0:-1]
		rootPath = os.sep.join(rootPath)

		#save root directory where python is executed from
		currDir = os.getcwd()
		#change working directory to sln file
		os.chdir(rootPath)

		configurations = pcConfigurations

		#strip extension
		filename = proj.split(os.sep)[-1]

		currPlatform = pcPlatform

		#for conf in configurations:
		retCode = 0
		if ".sln" in filename:
			for conf in configurations:
				command = [msBuildPath ,filename,"/p:Configuration="+conf,"/p:Platform=" + currPlatform,"/m","/p:BuildInParallel=true","/nr:false",msbuildVerbosityClp,msbuildVerbosity,"/t:Build", "/m:1"]

				if ShouldRunStep(f'{filename}|{currPlatform}|{conf}'):
					retCode = ExecuteBuild(command, filename,conf, currPlatform)
		else:
			target = "Build"
			if arguments.skipdebugbuild:
				target = "BuildRelease"
			elif arguments.skipreleasebuild:
				target = "BuildDebug"
			
			command = [msBuildPath ,filename,"/p:Platform=" + currPlatform,"/m", "/nr:false",msbuildVerbosityClp,msbuildVerbosity,"/t:" + target, "/m:1"]

			if ShouldRunStep(f'{filename}|{currPlatform}'):
				retCode = ExecuteBuild(command, filename,"All Configurations", currPlatform)

		if not args.printsteps and retCode != 0:
			errorOccured = True

		os.chdir(currDir)

	if errorOccured == True:
		return -1
	return 0

def BuildWindowsProjects(args):
	sanitizer_pass = args.switchNX and args.ubsan and not args.assetpipeline
	errorOccured = False
	msBuildPath = FindMSBuild17()
	if msBuildPath == "":
		print("Could not find MSBuild 17, Is Visual Studio 17 installed ?")
		sys.exit(-1)

	pcConfigurations = ["Debug", "Release"]
	pcPlatform = "x64"
	isWindows7 = int(platform.release()) < 10

	if args.skipdebugbuild:
		pcConfigurations.remove("Debug")

	if args.skipreleasebuild:
		pcConfigurations.remove("Release")

	switchPlatform = "NX64"

	if isWindows7:
		print("Detected Windows 7")
		if "DebugDx" in pcConfigurations : pcConfigurations.remove("DebugDx")
		if "ReleaseDx" in pcConfigurations : pcConfigurations.remove("ReleaseDx")
		if "Debug" in pcConfigurations : pcConfigurations.remove("Debug")
		if "Release" in pcConfigurations : pcConfigurations.remove("Release")
		skipAura = True


	xboxPlatform = "Gaming.Xbox.XboxOne.x64"

	projects = GetFilesPathByExtension("./Jenkins/","buildproj",False)
	if args.assetpipeline:
		projects = [path for path in projects if"assetpipeline" in path.lower()]

	#if MSBuild tasks were not found then parse all projects
	if len(projects) == 0:
		projects = GetFilesPathByExtension("./Examples_3/","sln",False)
		# Add Aura, Ephemeris, and RTGI
		projects.extend(GetFilesPathByExtension("../Custom-Middleware/Examples_3/","sln", False));
		# Remote editor
		projects.extend(GetFilesPathByExtension("../Remote-Editor/","sln", False));

	fileList = []
	msbuildVerbosity = "/verbosity:minimal"
	msbuildVerbosityClp = "/clp:ErrorsOnly;WarningsOnly;Summary"

	if args.printbuildoutput:
		msbuildVerbosity = "/verbosity:normal"
		msbuildVerbosityClp = "/clp:Summary;PerformanceSummary"

	if not args.xboxonly and not args.switchNX:
		# if true, filter everything that doesn't contain Win7 or contains HLSLParser
		# else, filter all platforms which aren't W10
		if isWindows7:
			filter_pattern = "^((?!Win7).)*$|HLSLParser"
		elif args.assetpipeline:
			filter_pattern = "^AssetPipeline"
		else:
			filter_pattern = "Android|Orbis|Prospero|Switch|Xbox|XBOXOne|Win7|Quest"

		if args.skipaura:
			filter_pattern += "|Aura"

		filter_pattern += "|NRC"
		proj_filters = re.compile(filter_pattern)

		for proj in projects:
			match = proj_filters.search(proj)
			if match:
				continue

			fileList.append(proj)


	if args.xbox:
		for proj in projects:
			if args.skipaura == True and "Aura" in proj:
				continue
			if "Xbox" in proj or "XBOXOne" in proj:
				fileList.append(proj)

	if args.switchNX:
		if sanitizer_pass:
			for proj in projects:
				if "Sanitizer_Pass_Switch" in proj:
					fileList.append(proj)
					break

			vcxprojects = GetFilesPathByExtension("./Switch/Examples_3/","vcxproj",False)
			AddSanitizers(vcxprojects, args.ubsan, False, isSwitch=True)
			solutions = GetFilesPathByExtension("./Switch/Examples_3/Unit_Tests","sln",False)
			FilterSolutionProjects(solutions[0])
		else:
			for proj in projects:
				if "Switch" in proj and not "Sanitizer_Pass" in proj:
					fileList.append(proj)

	for proj in fileList:
		if "orbis" in proj.lower():
			continue
		elif "prospero" in proj.lower():
			continue
		#get current path for sln file
		#strip the . from ./ in the path
		#replace / by the os separator in case we need // or \\
		rootPath = os.getcwd() + proj.strip('.')
		rootPath = rootPath.replace("/",os.sep)
		#need to get root folder of path by stripping the filename from path
		rootPath = rootPath.split(os.sep)[0:-1]
		rootPath = os.sep.join(rootPath)

		#save root directory where python is executed from
		currDir = os.getcwd()
		#change working directory to sln file
		os.chdir(rootPath)

		configurations = pcConfigurations

		#strip extension
		filename = proj.split(os.sep)[-1]

		#if filename == "VisibilityBuffer.sln" or filename == "Ephemeris.sln":
		#	if "DebugDx11" in configurations : configurations.remove("DebugDx11")
		#	if "ReleaseDx11" in configurations : configurations.remove("ReleaseDx11")
		#elif filename == "HLSLParser.sln":
		#	configurations = ["Debug", "Release"]

		#debug_capture is a PC app that interacts with an Xbox One
		#it's added to the Xbox build list only but should be compiled for PC
		if ("Xbox" in proj or "XBOXOne" in proj) and not "debug_capture" in proj.lower():
			currPlatform = xboxPlatform
		elif "Switch" in proj or "NX_VS2019" in proj:
			currPlatform = switchPlatform
		else:
			currPlatform = pcPlatform

		#for conf in configurations:
		retCode = 0
		if ".sln" in filename:
			for conf in configurations:
				if args.switchNX:
					command = [msBuildPath ,filename,"/p:Configuration="+conf,"/p:Platform=" + currPlatform,"/p:BuildInParallel=true","/nr:false",msbuildVerbosityClp,msbuildVerbosity,"/t:Build", "/m:1"]
				else:
					command = [msBuildPath ,filename,"/p:Configuration="+conf,"/p:Platform=" + currPlatform,"/m","/p:BuildInParallel=true","/nr:false",msbuildVerbosityClp,msbuildVerbosity,"/t:Build", "/m:1"]

				if isWindows7:
					command.append("/p:WindowsTargetPlatformVersion=8.1")

				if ShouldRunStep(f'{filename}|{currPlatform}|{conf}'):
					retCode = ExecuteBuild(command, filename,conf, currPlatform)
		else:
			target = "Build"
			if arguments.skipdebugbuild:
				target = "BuildRelease"
			elif arguments.skipreleasebuild:
				target = "BuildDebug"
			
			command = [msBuildPath ,filename,"/p:Platform=" + currPlatform,"/m", "/nr:false",msbuildVerbosityClp,msbuildVerbosity,"/t:" + target, "/m:1"]

			if isWindows7:
				command.append("/p:WindowsTargetPlatformVersion=8.1")

			if ShouldRunStep(f'{filename}|{currPlatform}'):
				retCode = ExecuteBuild(command, filename,"All Configurations", currPlatform)

		if not args.printsteps and retCode != 0:
			errorOccured = True

		os.chdir(currDir)

	if errorOccured == True:
		return -1
	return 0

def BuildOrbisProjects(skipDebug, skipRelease, printMSBuild, ubsan, asan):
	sanitizer_pass = ubsan or asan
	errorOccured = False
	msBuildPath = FindMSBuild17()

	configurations = ["Debug", "Release"]

	if skipDebug:
		configurations.remove("Debug")

	if skipRelease:
		configurations.remove("Release")

	#xboxConfigurations = ["Debug","Release"]

	if msBuildPath == "":
		print("Could not find MSBuild 17, Is Visual Studio 17 installed ?")
		sys.exit(-1)

	projects = GetFilesPathByExtension("./Jenkins/","buildproj",False)

	#if MSBuild tasks were not found then parse all projects
	if len(projects) == 0:
		projects = GetFilesPathByExtension("./Examples_3/","sln",False)

	fileList = []
	msbuildVerbosity = "/verbosity:minimal"
	msbuildVerbosityClp = "/clp:ErrorsOnly;WarningsOnly;Summary"

	if printMSBuild:
		msbuildVerbosity = "/verbosity:normal"
		msbuildVerbosityClp = "/clp:Summary;PerformanceSummary"

	if sanitizer_pass:
		for proj in projects:
			if "Sanitizer_Pass_Orbis" in proj:
				fileList.append(proj)
				break

		vcxprojects = GetFilesPathByExtension("./PS4/Examples_3/","vcxproj",False)
		AddSanitizers(vcxprojects, ubsan, asan, isOrbis=True)
		solutions = GetFilesPathByExtension("./PS4/Examples_3/Unit_Tests","sln",False)
		FilterSolutionProjects(solutions[0])
	else:
		for proj in projects:
			if "Orbis" in proj and not "Sanitizer_Pass" in proj:
				fileList.append(proj)

	for proj in fileList:
		platform = "ORBIS"
		#get current path for sln file
		#strip the . from ./ in the path
		#replace / by the os separator in case we need // or \\
		rootPath = os.getcwd() + proj.strip('.')
		rootPath = rootPath.replace("/",os.sep)
		#need to get root folder of path by stripping the filename from path
		rootPath = rootPath.split(os.sep)[0:-1]
		rootPath = os.sep.join(rootPath)

		#save root directory where python is executed from
		currDir = os.getcwd()
		#change working directory to sln file
		os.chdir(rootPath)

		#strip extension
		filename = proj.split(os.sep)[-1]

		#hard code the configurations for Aura for now as it's not implemented for Vulkan runtime
		if filename == "VisibilityBuffer.sln":
			if "DebugDx11" in configurations : configurations.remove("DebugDx11")
			if "ReleaseDx11" in configurations : configurations.remove("ReleaseDx11")
		elif filename == "HLSLParser.sln" or "VideoStreamServer" in filename :
			configurations = ["Debug", "Release"]
			platform="x64"

		#for conf in configurations:
		retCode = 0
		if ".sln" in filename:
			for conf in configurations:
				command = [msBuildPath ,filename,"/p:Configuration="+conf,"/p:Platform=" + platform,"/m","/p:BuildInParallel=true","/nr:false",msbuildVerbosityClp,msbuildVerbosity,"/t:Build","/m:1"]
				if ShouldRunStep(f'{filename}|{platform}|{conf}'):
					retCode = ExecuteBuild(command, filename,conf, platform)
		else:
			target = "Build"
			if arguments.skipdebugbuild:
				target = "BuildRelease"
			elif arguments.skipreleasebuild:
				target = "BuildDebug"
			
			command = [msBuildPath ,filename,"/p:Platform=" + platform,"/m", "/nr:false",msbuildVerbosityClp,msbuildVerbosity,"/t:" + target,"/m:1"]
			if ShouldRunStep(f'{filename}|{platform}'):
				retCode = ExecuteBuild(command, filename,"All Configurations", platform)

		if retCode != 0:
			errorOccured = True

		os.chdir(currDir)

	if errorOccured == True:
		return -1
	return 0

def AddSanitizers(vcxprojects, ubsan, asan, isSwitch = False, isOrbis = False):
	if not ShouldRunStep("AddSanitizersToProjects"):
		return

	sanitizer_flags = ""

	if ubsan and asan:
		sanitizer_flags = "<AdditionalOptions>-fsanitize=undefined -fsanitize=address %(AdditionalOptions)</AdditionalOptions>\n"
	elif ubsan:
		if isSwitch: # add an extra flag to make UB errors unrecoverable, which halts execution.
			sanitizer_flags = "<AdditionalOptions>-fsanitize=undefined -fno-sanitize-recover=undefined %(AdditionalOptions)</AdditionalOptions>\n"
		else:
			sanitizer_flags = "<AdditionalOptions>-fsanitize=undefined %(AdditionalOptions)</AdditionalOptions>\n"
	else:
		sanitizer_flags = "<AdditionalOptions>-fsanitize=address %(AdditionalOptions)</AdditionalOptions>\n"

	for vcxproj in vcxprojects:
		if "Libraries" in vcxproj:
			continue

		proj = vcxproj.split("\\")

		if proj[-1][:-8] not in sanitizer_UTs:
			continue

		output = ""
		f = open(vcxproj)
		for line in f:
			output += line
			line = line.strip()
			if line == "<ClCompile>":
				output += sanitizer_flags
			elif isSwitch and line == "<Link>":
				output += sanitizer_flags
		f.close()

		f = open(vcxproj, "w")
		f.write(output)
		f.close()

def RemoveSanitizers(arguments):
	if not ShouldRunStep("RemoveSanitizersFromProjects"):
		return

	vcxprojects = None

	if arguments.orbis:
		vcxprojects = GetFilesPathByExtension("./PS4/Examples_3/", "vcxproj", False)
	elif arguments.prospero:
		vcxprojects = GetFilesPathByExtension("./Prospero/Examples_3/", "vcxproj", False)
	elif arguments.switchNX:
		vcxprojects = GetFilesPathByExtension("./Switch/Examples_3/", "vcxproj", False)

	if vcxprojects:
		for vcxproj in vcxprojects:
			if "Libraries" in vcxproj:
				continue

			proj = vcxproj.split("\\")

			if proj[-1][:-8] not in sanitizer_UTs:
				continue

			output = ""
			f = open(vcxproj)
			for line in f:
				if line.startswith("<AdditionalOptions>-fsanitize"):
					continue
				output += line
			f.close()

			f = open(vcxproj, "w")
			f.write(output)
			f.close()

def BuildProsperoProjects(skipDebug, skipRelease, printMSBuild, ubsan, asan):
	sanitizer_pass = ubsan or asan
	errorOccured = False
	msBuildPath = FindMSBuild17()

	configurations = ["Debug", "Release"]

	if skipDebug:
		configurations.remove("Debug")

	if skipRelease:
		configurations.remove("Release")

	#xboxConfigurations = ["Debug","Release"]

	if msBuildPath == "":
		print("Could not find MSBuild 17, Is Visual Studio 17 installed ?")
		sys.exit(-1)

	projects = GetFilesPathByExtension("./Jenkins/","buildproj",False)

	#if MSBuild tasks were not found then parse all projects
	if len(projects) == 0:
		projects = GetFilesPathByExtension("./Prospero/Examples_3/","sln",False)

	fileList = []
	msbuildVerbosity = "/verbosity:minimal"
	msbuildVerbosityClp = "/clp:ErrorsOnly;WarningsOnly;Summary"

	if printMSBuild:
		msbuildVerbosity = "/verbosity:normal"
		msbuildVerbosityClp = "/clp:Summary;PerformanceSummary"

	if sanitizer_pass:
		for proj in projects:
			if "Sanitizer_Pass_Prospero" in proj:
				fileList.append(proj)
				break

		vcxprojects = GetFilesPathByExtension("./Prospero/Examples_3/","vcxproj",False)
		AddSanitizers(vcxprojects, ubsan, asan)
		solutions = GetFilesPathByExtension("./Prospero/Examples_3/Unit_Tests","sln",False)
		FilterSolutionProjects(solutions[0])
	else:
		for proj in projects:
			if "Prospero" in proj and not "Sanitizer_Pass" in proj:
				fileList.append(proj)

	for proj in fileList:
		platform = "Prospero"
		#get current path for sln file
		#strip the . from ./ in the path
		#replace / by the os separator in case we need // or \\
		rootPath = os.getcwd() + proj.strip('.')
		rootPath = rootPath.replace("/",os.sep)
		#need to get root folder of path by stripping the filename from path
		rootPath = rootPath.split(os.sep)[0:-1]
		rootPath = os.sep.join(rootPath)

		#save root directory where python is executed from
		currDir = os.getcwd()
		#change working directory to sln file
		os.chdir(rootPath)

		#strip extension
		filename = proj.split(os.sep)[-1]

		if filename == "VisibilityBuffer.sln":
			if "DebugDx11" in configurations : configurations.remove("DebugDx11")
			if "ReleaseDx11" in configurations : configurations.remove("ReleaseDx11")
		elif filename == "HLSLParser.sln" or "VideoStreamServer" in filename :
			configurations = ["Debug", "Release"]
			platform="x64"

		#for conf in configurations:
		retCode = 0
		if ".sln" in filename:
			for conf in configurations:
				command = [msBuildPath ,filename,"/p:Configuration="+conf,"/p:Platform=" + platform,"/m","/p:BuildInParallel=false","/nr:false",msbuildVerbosityClp,msbuildVerbosity,"/t:Build","/m:1"]
				if ShouldRunStep(f'{filename}|{platform}|{conf}'):
					retCode = ExecuteBuild(command, filename,conf, platform)
		else:
			target = "Build"
			if arguments.skipdebugbuild:
				target = "BuildRelease"
			elif arguments.skipreleasebuild:
				target = "BuildDebug"
			
			command = [msBuildPath ,filename,"/p:Platform=" + platform,"/m", "/nr:false",msbuildVerbosityClp,msbuildVerbosity,"/t:" + target,"/m:1"]
			if ShouldRunStep(f'{filename}|{platform}'):
				retCode = ExecuteBuild(command, filename,"All Configurations", platform)

		if retCode != 0:
			errorOccured = True

		os.chdir(currDir)

	if errorOccured == True:
		return -1
	return 0

#check memory leak file using regex
#searchs for %d memory leaks found:
#if it finds that string it will print the contents of the leaks file
#then returns True
#otherwise if no leaks found or the file doesn't exist return false
def FindMemoryLeaks(memLeakLog) -> bool:
	if arguments.printsteps:
		return False

	if not os.path.exists(memLeakLog):
		print("Could not find the memory leak log file.")
		print(memLeakLog)
		return False

	lines = []
	with open(memLeakLog,'rt') as f:
		lines = f.readlines()
	lineContents = "".join(lines)
	# try to match the number of leaks. if this doesn't match a valid ressult then no leaks were detected.
	leaksMatch = re.findall(r"^(\d+)\s+memory leak+(s)? found:$", lineContents, re.MULTILINE | re.IGNORECASE)
	if len(leaksMatch) > 0:
		# find all text with ----- that separates the different memleaks sections
		iteratorMatches = re.finditer(r"(----*.*?)$", lineContents, re.MULTILINE | re.IGNORECASE)
		iterList = list(iteratorMatches)
		print("Detected the following leaks")
		#try to print only section containing the source of leaks
		if len(iterList) > 3:
			print (lineContents[iterList[2].start(0):iterList[3].end(0)])
		else:
		#if failed to get correct section then print whole file
			print (lineContents)
		return True

	print("No Leaks detected.")
	return False

def RecordBenchmarkFilePath(platform, appName, pathToSearch ):
	profiles = GetFilesPathByExtension(pathToSearch,"profile", False, 1)
	targetProfiles = []
	for profile in profiles:
		if appName in profile:
			targetProfiles.append(profile)
			targetProfiles.sort(reverse=True)

	if len(targetProfiles) == 0:
		return None

	lines = []
	with open(targetProfiles[0],'rt') as f:
		lines = f.readlines()
	lineContents = "".join(lines)
	if platform not in benchmarkFiles:
		benchmarkFiles[platform] = []
	benchmarkFiles[platform].append( {"Application":appName, "Data":lineContents} )
	return lineContents

def CheckDiffContents(relevantChangeStr, targetBranch="origin/master", ignoreWhitespaces=True):

	diffCommand = ["git", "diff", targetBranch]

	if ignoreWhitespaces:
		diffCommand += [ "--ignore-all-space" ]

	output = ExecuteCommandWOutput(diffCommand) + ['\n'] + ExecuteCommandWOutput(["git", "submodule", "foreach", "--recursive"] + diffCommand)

	retValue = 0
	currentDiff = ""
	newFile = False
	for line in output:
		try:
			utfLine = line.decode('utf-8')

			if utfLine.startswith('diff'):
				currentDiff = utfLine
				newFile = False  #reset new file flag for each new diff section

			#new files in git diff are indicated with /dev/null - no need to diff them
			if "dev/null" in utfLine:
				newFile = True
				print(f"New file detected in diff: {currentDiff}")

			if (utfLine.startswith('+') or utfLine.startswith('-')) and not newFile:
				#filter out diffs on the actual jenkinsfile
				if "JenkinsPipeline_Gitlab" in currentDiff:
					continue
				if relevantChangeStr in utfLine:
					print("{} is found in diff against {}".format(relevantChangeStr, targetBranch))
					print("Relevant {} line: \n {}".format(currentDiff, utfLine))
					retValue = 1

		except:
			continue

	return retValue

def CheckCopyright(directory_path):
	def MatchesExclusion(path : str, exclude : list):
		for exc in exclude:
			if path.find(exc) != -1:
				return True
		return False

	def MatchesExtension(path : str, extensions : list):
		for ext in extensions:
			if path.endswith(ext):
				return True
		return False

	def FileContainsAny(path : str, lines : list):
		with open(path, 'r') as file:
			try:
				content = file.read()
				for line in lines:
					if line in content:
						return True
			except Exception as ex:
				print("Couldn't parse file '{}'".format(path))
				print("    Exception: {}".format(ex))
		return False

	def FindFilesWithoutLine(dir_path, extensions, lines, exclude = [], recursive = True) -> list:

		result = []
		for path in os.listdir(dir_path):
			path = os.path.join(dir_path, path)
			if MatchesExclusion(os.path.realpath(path), exclude):
				continue

			if os.path.isfile(path):
				if MatchesExtension(path, extensions) and not FileContainsAny(path, lines):
					result += [ path ]
			elif os.path.isdir(path) and recursive:
				result += FindFilesWithoutLine(path, extensions, lines, exclude, recursive)

		return result

	# Please don't just put this line in the file, put the entire copyright notice copied from some file
	copyright_lines = [
		"Copyright (c) 2017-2025 The Forge Interactive Inc."
	]

	exclude = [
		'.git',
		'ThirdParty',  # TODO: Might be good to check copyright notices on the ThirdParty libs we changed that should have a copyright notice
		'cpplint',
		'ShaderList.fsl',
		'android_native_app_glue.c',
		'licenseheaders',
		'Data',

		# Copyright - Kostas Anagnostou
		os.path.join('Custom-Middleware', 'Examples_3', 'Ephemeris', 'src', 'Shaders', 'FSL', 'FXAA.frag.fsl'),
		os.path.join('Examples_3', 'Unit_Tests', 'src', '09a_HybridRaytracing', '09a_HybridRaytracing.cpp'),

		# Sony files
		os.path.join('Prospero', 'Common_3', 'OS', 'Prospero', 'user_malloc.c'),
		os.path.join('PS4', 'Common_3', 'OS', 'Orbis', 'user_malloc.c'),
		os.path.join('PS4', 'Common_3', 'Graphics', 'Gnm', 'BuiltinShaders', 'CS_'),
		os.path.join('PS4', 'Common_3', 'Graphics', 'Gnm', 'BuiltinShaders', 'VS_'),
	]
	extensions = [
		'.h',
		'.c',
		'.cpp',
		'.fsl',
		".py"
	]

	files = FindFilesWithoutLine(directory_path, extensions, copyright_lines, exclude)

	if len(files) > 0:
		for file_path in files:
			print(file_path)
		return -1

	return 0

def CleanupHandler(signum, frame):
	global setDefines
	global setMemTracker
	global sanitizers_cleanup
	global arguments
	print("Bye.")

	#need to change to rootpath otherwise
	#os won't find the files to modify
	os.chdir(sys.path[0])

	if setDefines == True or setMemTracker == True:
		#Remove all defines for automated testing
		RemoveTestingPreProcessor()

	if sanitizers_cleanup:
		RemoveSanitizers(arguments)
		RemoveSanitizerSolution(arguments)

	exit(1)

def SanitizersSupported(arguments, darwin):
	if arguments.asan and arguments.tsan:
		print("Error: asan and tsan cannot be enabled at the same time.")
		return False

	if arguments.orbis and arguments.tsan:
		print("Error: tsan not supported on PS4.")
		return False

	if arguments.prospero and arguments.tsan:
		print("Error: tsan not supported on PS5.")
		return False

	if darwin and arguments.tsan and not arguments.skipiosbuild:
		print("Error: tsan not supported on iOS.")
		return False

	if arguments.switchNX:
		if arguments.asan:
			print("Error: asan not supported on Switch.")
			return False

		if arguments.tsan:
			print("Error: tsan not supported on Switch.")
			return False

	return True


def MainLogic():
	global setDefines
	global setMemTracker
	global maxIdleTime
	global sanitizers_cleanup
	global arguments
	#TODO: Maybe use simpler library for args
	parser = argparse.ArgumentParser(description='Process the Forge builds')
	parser.add_argument('--clean', action="store_true", help='If enabled, will delete all unversioned and untracked files/folder excluding the Art folder.')
	parser.add_argument('--prebuild', action="store_true", help='If enabled, will run PRE_BUILD if assets do not exist.')
	parser.add_argument('--forceprebuild', action="store_true", help='If enabled, will call PRE_BUILD even if assets exist.')
	parser.add_argument('--xbox', action="store_true", help='Enable xbox building')
	parser.add_argument('--xboxonly', action="store_true", help='Enable xbox building')
	parser.add_argument('--switchNX', action="store_true", help='Enable Switch building')
	parser.add_argument('--orbis', action="store_true", default=False, help='Enable orbis building')
	parser.add_argument('--prospero', action="store_true", default=False, help='Enable prospero building')
	parser.add_argument("--skipiosbuild", action="store_true", default=False, help='Disable iOS building')
	parser.add_argument("--skipmacosbuild", action="store_true", default=False, help='Disable Macos building')
	parser.add_argument("--skipioscodesigning", action="store_true", default=False, help='Disable iOS code signing during build stage')
	parser.add_argument('--testing', action="store_true", help='Test the apps on current platform')
	parser.add_argument('--ios', action="store_true", help='Needs --testing. Enable iOS testing')
	parser.add_argument("--iosid", type=str, default="-1", help='Use a specific ios device. Id taken from ios-deploy --detect.')
	parser.add_argument('--macos', action="store_true", help='Needs --testing. Enable macOS testing')
	parser.add_argument('--android', action="store_true", help='Enable android building')
	parser.add_argument('--quest', action="store_true", help='Enable Quest building')
	parser.add_argument('--defines', action="store_true", help='Enables pre processor defines for automated testing.')
	parser.add_argument('--gpuselection', action="store_true", help='Enables pre processor defines for using active gpu determined from activeTestingGpu.cfg.')
	parser.add_argument('--timeout',type=int, default="45", help='Specify timeout, in seconds, before app is killed when testing. Default value is 45 seconds.')
	parser.add_argument('--skipdebugbuild', action="store_true", help='If enabled, will skip Debug build.')
	parser.add_argument('--skipreleasebuild', action="store_true", help='If enabled, will skip Release build.')
	parser.add_argument('--printbuildoutput', action="store_true", help='If enabled, will print output of project builds.')
	parser.add_argument('--skipaura', action="store_true", help='If enabled, will skip building aura.')
	parser.add_argument('--skipdx11', action="store_true", help='If enabled, will skip building DX11.')
	parser.add_argument('--xcodederiveddatapath', type=str, default='Null', help = 'Uses a specific path relative to root of project for derived data. If null then it uses the default location for derived data')
	parser.add_argument('--preserveworkingdir', action="store_true", help='If enabled, will keep working directory as is instead of changing it to path of PyBuild.')
	parser.add_argument('--defineonly', action="store_true", help='If enabled, will set defines and exit.')
	parser.add_argument('--buildshaders', default=False, action="store_true", help='If enabled, will set defines and exit.')
	parser.add_argument("--checkdiffcontents", type=str, default="-1", help='Check for given string in diff of MR. If found then a comment will be posted on Gitlab.')
	parser.add_argument("--checkcopyright", action="store_true", default=False, help='Check that new files contain the correct copyright notice. If found then a comment will be posted on Gitlab.')
	parser.add_argument("--ubsan", action="store_true", help='Enable the Undefined Behavior sanitizer. Can be paired with one of [--asan, --tsan] but not both.')
	parser.add_argument("--asan", action="store_true", help='Enable the Address sanitizer. Can be paired with --ubsan only.')
	parser.add_argument("--tsan", action="store_true", help='Enable the Thread sanitizer. Can be paired with --ubsan only.')
	parser.add_argument('--benchmark',type=int, default="-1", help='Specify number of frames to benchmark. Default value is -1 which means no benchmarking.')
	parser.add_argument("--assetpipeline", action="store_true", default=False, help='Build the asset pipeline exclusively, on macos, windows and manjaro')
	parser.add_argument("--printsteps", action="store_true", default=False, help='Prints the individual steps that can be run with --runstep')
	parser.add_argument("--runstep", type=str, default="", help='Specifies a specific step to run. List stages with --printsteps')
	parser.add_argument('--browserstack', action="store_true", help='Builds for or tests on BrowserStack')
	parser.add_argument('--bsonly', action="store_true", help='Builds for or tests on BrowserStack')
	parser.add_argument("--bsparams", action="store_true", default=False, help='Flags whether to parse Browserstack params passed on the CLI')
	parser.add_argument("--phonelist", nargs='+', default=None, help='List of phone info to test')
	parser.add_argument('--bstriggertype', type=str, default="Local", help=f'Specify the Browserstack Trigger Type. Supported Types: {supported_bs_trigger_types}')
	parser.add_argument('--rundebug', action="store_true", default=False, help='Flag to run the Debug build instead of the default Release')
	parser.add_argument('--fslanalysisonly', action="store_true", default=False, help='Limit testing to the minimum to obtain FSL Analysis results')
	parser.add_argument('--nrc', action="store_true", help='NRC build and test')

	AddConfigFileArgs(parser)

	#TODO: remove the test in parse_args
	arguments = parser.parse_args()

	systemOS = platform.system()

	# filter out arguments
	sanitizer_pass = arguments.ubsan or arguments.asan or arguments.tsan
	sanitizers_cleanup = sanitizer_pass and (arguments.orbis or arguments.prospero or arguments.switchNX) and not arguments.testing

	if sanitizer_pass and arguments.fslanalysisonly:
		print("Skipping sanitizer pass due to fslanalysisonly flag")
		exit(0)

	#Handle browserstack arguments
	if arguments.bsonly or arguments.bsparams:
		arguments.browserstack = True

	if arguments.browserstack:
		if arguments.bstriggertype.upper() not in supported_bs_trigger_types:
			print(f"Invalid Browserstack trigger type. Supported Types: {supported_bs_trigger_types}")
			exit(1)

	#early out for unsupported options
	if arguments.assetpipeline:
		def errorMessageUnsupported(message):
			print(message)
			sys.exit(-1)
		if arguments.xbox:
			errorMessageUnsupported("--assetpipeline command invalid with --xbox ")
		if arguments.switchNX:
			errorMessageUnsupported("--assetpipeline command invalid with --switchNX ")
		if arguments.orbis:
			errorMessageUnsupported("--assetpipeline command invalid with --orbis ")
		if arguments.prospero:
			errorMessageUnsupported("--assetpipeline command invalid with --prospero ")
		if arguments.android:
			errorMessageUnsupported("--assetpipeline command invalid with --android ")
		if arguments.quest:
			errorMessageUnsupported("--assetpipeline command invalid with --quest ")
		if sanitizer_pass:
			errorMessageUnsupported("--assetpipeline command invalid with sanitizer options ")

	if sanitizer_pass and not SanitizersSupported(arguments, systemOS == "Darwin"):
		sys.exit(-1) # fail Jenkins if sanitizers not supported

	if arguments.buildshaders:
		_filedir = os.path.dirname(os.path.abspath(__file__))
		process = subprocess.Popen('python -u ' + os.path.join(_filedir, 'PyBuildShaders.py'))
		process.communicate()
		if process.returncode != 0:
			return process.returncode
		return

	if not arguments.checkdiffcontents == "-1" and not arguments.checkdiffcontents=="":
		os.chdir(sys.path[0])
		exit(CheckDiffContents(arguments.checkdiffcontents))

	if arguments.checkcopyright:
		exit(CheckCopyright(os.getcwd()))

	#if we want to run based on active gpu config
	#we need defines macros
	if arguments.gpuselection:
		arguments.defines = True

	#add cleanup handler in case app gets interrupted
	#keyboard interrupt
	#removing defines
	signal.signal(signal.SIGINT, CleanupHandler)

	#change path to scripts location
	if not arguments.preserveworkingdir:
		script_path = os.path.abspath(__file__)
		script_dir = os.path.dirname(script_path)
		os.chdir(script_dir)

	returnCode = 0


	if (arguments.xbox is not True and arguments.xboxonly is not True) or "GXDKLatest" not in os.environ:
		arguments.xbox = False
		arguments.xboxonly = False

	#if we doing xbox only make sure the --xbox argument is enabled.
	if arguments.xboxonly:
		arguments.xbox = True

	setDefines = arguments.defines
	SaveConfigFileArgs(arguments)
	if setDefines == True or config_file_options:
		AddTestingPreProcessor(arguments.gpuselection, arguments.browserstack)

	# workaround to just set defines and avoid the signal handler to revert those changes
	if arguments.defineonly:
		signal.signal(signal.SIGINT, signal.default_int_handler)
		sys.exit(0)

	#PRE_BUILD step
	#if only the prebuild argument is provided but Art folder exists then PRE_BUILd isn't run
	#if only the forceprebuild argument is provided PRE_BUILD runs even if art folder exists
	#this is good for jenkins as we don't want to call PRE_BUILD if art asset exists
	if arguments.prebuild ==  True or arguments.forceprebuild == True:
		if os.path.isdir("./Art") == False or arguments.forceprebuild == True:
			if systemOS == "Windows":
				ExecuteCommand(["PRE_BUILD.bat"], sys.stdout)
			else:
				ExecuteCommand(["sh","PRE_BUILD.command"], sys.stdout)

	#exclusing asset pipeline testing
	if arguments.assetpipeline and  arguments.testing:
		returnCode = TestAssetPipeline()
	elif arguments.testing:
		platformName = "MacOS"
		maxIdleTime = max(arguments.timeout,1)
		assetPipelineReturnCode = 0
		#Build for Mac OS (Darwin system)
		if systemOS == "Darwin":
			if not sanitizer_pass and not arguments.browserstack:
				assetPipelineReturnCode = TestAssetPipeline()
			returnCode = TestXcodeProjects(arguments.ios, arguments.macos, arguments.browserstack, arguments.iosid, arguments.benchmark, sanitizer_pass)
		elif systemOS == "Windows":
			if arguments.orbis == True:
				platformName = "Orbis"
				returnCode = TestOrbisProjects(arguments.benchmark, sanitizer_pass)
			elif arguments.prospero == True:
				platformName = "Prospero"
				returnCode = TestProsperoProjects(arguments.benchmark, sanitizer_pass)
			elif arguments.xbox == True:
				platformName = "Xbox"
				returnCode = TestXboxProjects(arguments.benchmark)
			elif arguments.switchNX == True:
				platformName = "Switch"
				returnCode = TestNintendoSwitchProjects(arguments.benchmark, sanitizer_pass)
			elif arguments.android == True:
				platformName = "Android"
				returnCode = TestAndroidProjects(arguments.benchmark, False, arguments.browserstack)
			elif arguments.quest == True:
				platformName = "Quest"
				returnCode = TestAndroidProjects(arguments.benchmark, True)
			elif arguments.nrc == True:
				platformName = "NRC"
				returnCode = TestNRCProjects(arguments.benchmark, True)
			else:
				platformName = "Windows"
				assetPipelineReturnCode = TestAssetPipeline()
				returnCode = TestWindowsProjects(arguments.gpuselection, arguments.benchmark)
		elif systemOS.lower() == "linux" or systemOS.lower() == "linux2":
			platformName = "Manjaro"
			assetPipelineReturnCode = TestAssetPipeline()
			returnCode = TestLinuxProjects(arguments.benchmark)

		#make sure both tests pass
		if assetPipelineReturnCode != 0:
			returnCode = assetPipelineReturnCode

		if arguments.benchmark > 0:
			filename = f"{platformName}Benchmarks.results"
			if os.path.exists(filename):
				os.remove(filename)
			with open(filename, 'w',  encoding='utf-8') as outfile:
				json.dump(benchmarkFiles, outfile, indent=4)
	else:
		#Clean before Building removing everything but the art folder
		if arguments.clean == True:
			print("Cleaning the repo")
			os.environ["GIT_ASK_YESNO"] = "false"
			ExecuteCommand(["git", "clean" , "--exclude=Art","--exclude=/**/OpenSource/*", "--exclude=/**/Android-arm64-v8a/**", "-fdx"],sys.stdout)
			ExecuteCommand(["git", "submodule", "foreach", "--recursive","git clean -fdfx"], sys.stdout)
		#Build for Mac OS (Darwin system)
		if systemOS== "Darwin":
			returnCode = BuildXcodeProjects(arguments)
		elif systemOS == "Windows":
			if arguments.quest:
				returnCode = BuildAndroidProjects(arguments.skipdebugbuild, arguments.skipreleasebuild, arguments.printbuildoutput, True)
			elif arguments.android:
				returnCode = BuildAndroidProjects(arguments.skipdebugbuild, arguments.skipreleasebuild, arguments.printbuildoutput, False)
			elif arguments.orbis:
				returnCode = BuildOrbisProjects(arguments.skipdebugbuild, arguments.skipreleasebuild, arguments.printbuildoutput, arguments.ubsan, arguments.asan)
			elif arguments.prospero:
				returnCode = BuildProsperoProjects(arguments.skipdebugbuild, arguments.skipreleasebuild, arguments.printbuildoutput, arguments.ubsan, arguments.asan)
			elif arguments.nrc:
				returnCode = BuildNRCProjects(arguments)
			else:
				returnCode = BuildWindowsProjects(arguments)
		elif systemOS.lower() == "linux" or systemOS.lower() == "linux2":
			returnCode = BuildLinuxProjects(arguments)

	PrintResults()

	#Clean up
	if arguments.defines:
		RemoveTestingPreProcessor()

	if sanitizers_cleanup:
		RemoveSanitizers(arguments)
		RemoveSanitizerSolution(arguments)

	if arguments.runstep != "" and not lastStepRan:
		raise Exception(f'Unknown step id "{arguments.runstep}"!')

	#return for jenkins
	sys.exit(returnCode)

if __name__ == "__main__":
	MainLogic()
