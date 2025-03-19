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

"""
This file is a first attempt at extracting and refactoring the testing code from `PyBuild.py`.
ReloadServer is an extension to all projects, so a ReloadServer test should reuse existing
test infrastructure as much as possible to benefit from things like memory leak detection and logging.
In May 2023, `PyBuild.py` was in a state where it was difficult to reuse code, so this file was
created as an example of how to build a minimally reusable live-device testing infrastructure. While all
of the testing code has been ported from `PyBuild.py`, only the parts used by ReloadServer tests have 
been thoroughly tested. However any future efforts to refactor/organize `PyBuild.py` and to add features
to the testing infrastructure can use this file as a starting point. This file was written quickly with a 
specific goal in mind, so any ideas on how to improve the infrastructure and clean up the code are welcome.

NOTES:
    - Use `pathlib.Path` instead of `os.path`/`str` EVERYWHERE, it is always better
    - Use f-strings (e.g. f'{a} + {b} = {a + b}') EVERYWHERE, they are always better
    - Do not use `subprocess` functions, use `execute` instead
    - Do not use `with open(path) as f`, use `pathlib.Path.read_text` instead (same for writing)
    - Avoid the use of globals
    - Avoid the use of dictionaries (create a class instead)
    - Avoid copying/pasting and hard-coding/code duplication AS MUCH AS POSSIBLE
"""

# NOTE: Any Python linter/IDE can tell you which imports are unused,
# so we do not need to keep track manually. If you want to see why
# an import is needed, comment it out and follow the errors.
# Also, writing Python without IDE support, type hints and linting is 
# INCREDIBLY error-prone even for experts, so you should probably avoid that.
import argparse
import base64
import io
import json
import os
import re
import shutil
import sys
import signal
import subprocess
import time
import zipfile
import hashlib
from abc import ABC, abstractmethod
from enum import Enum
from pathlib import Path
from typing import List, Tuple, Optional, Union, Callable
from os import PathLike
from subprocess import Popen, CompletedProcess
from xml.etree import ElementTree
from PyBuild import TestScreenshots

# NOTE: Globals go here and are SNAKE_CASE
CWD = os.getcwd()
WIN32 = os.name == 'nt'
XBOX_GDK = Path(os.environ.get('GameDK', ''))
XBOX_GDK_LATEST = Path(os.environ.get('GameDKLatest', ''))
NINTENDO_SDK = Path(os.environ.get('NINTENDO_SDK_ROOT', ''))
SCE_SDK = Path(os.environ.get('SCE_ROOT_DIR', ''))
LOCAL_APPDATA = Path(os.environ.get('LOCALAPPDATA', ''))
WINDOWS_KD = Path('C:\\Program Files (x86)\\Windows Kits\\10\\Debuggers\\x64\\kd.exe')
VULKAN_SDK = Path('Common_3/Graphics/ThirdParty/OpenSource/VulkanSDK')
FSL_ROOT = Path('Common_3/Tools/ForgeShadingLanguage')
SERVER_ROOT = Path('Common_3/Tools/ReloadServer')
SHADER_ROOT = Path('Examples_3/Unit_Tests/src/01_Transformations/Shaders/FSL')
MAX_IDLE_TIME = 10

class ProcessResult(object):
    def __init__(self, start_time: float, proc: CompletedProcess):
        self.time_taken = time.time() - start_time
        self.args = proc.args
        self.code = proc.returncode
        self.stdout = b'' if not proc.stdout else proc.stdout
        self.stderr = b'' if not proc.stderr else proc.stderr

    def stdout_str(self) -> str:
        return self.stdout.decode('utf8')

    def stderr_str(self) -> str:
        return self.stderr.decode('utf8')

    def stdout_json(self) -> dict:
        return json.loads(self.stdout_str())


class BenchResult(object):
    def __init__(self, name: str, path: Path, data: str):
        self.name = name
        self.path = path
        self.data = data


class Device(ABC):
    def setup(self):
        pass

    def cleanup(self):
        pass

    def setup_test(self, is_sanitizer: bool):
        pass

    def teardown_test(self):
        pass

    def install(self, exe: Path):
        pass

    @abstractmethod
    def run(self, exe: Path, args: str) -> ProcessResult:
        raise NotImplementedError()

    def kill(self, exe: Path):
        pass

    def crash_dump(self, exe: Path):
        pass


class Test(ABC):
    @abstractmethod
    def name(self) -> str:
        raise NotImplementedError()

    @abstractmethod
    def run(self):
        raise NotImplementedError()

    def bench_result(self) -> Optional[BenchResult]:
        return None


class Platform(Enum):
    Win10 = 'Win10'
    Linux = 'Linux'
    MacOS = 'MacOS'
    IOS = 'IOS'
    Android = 'Android'
    PS4 = 'PS4'
    PS5 = 'PS5'
    XboxS = 'XboxS'
    XboxOne = 'XboxOne'
    Switch = 'Switch'
    Quest = 'Quest'
    SteamDeck = 'SteamDeck'

    def __str__(self):
        return self.name
    def is_pc(self) -> bool:
        return self == Platform.Win10 \
            or self == Platform.Linux \
            or self == Platform.MacOS
    
    def is_mobile(self) -> bool:
        return self == Platform.IOS \
            or self == Platform.Android
    
    def is_console(self) -> bool:
        return self == Platform.PS4 \
            or self == Platform.PS5 \
            or self == Platform.Switch \
            or self == Platform.XboxS \
            or self == Platform.XboxOne \
            or self == Platform.Quest \
            or self == Platform.SteamDeck

    def device(self) -> Device:
        if self.is_pc():
            return PC(self)
        elif self == Platform.PS4:
            return PS4()
        elif self == Platform.PS5:
            return PS5()
        elif self == Platform.Android:
            return Android()
        elif self == Platform.IOS:
            return IOS()
        elif self == Platform.XboxS or self == Platform.XboxOne:
            return Xbox()
        elif self == Platform.Switch:
            return Switch()
        else:
            raise NotImplementedError(f'Implement device for `{self}`')

    def root(self) -> Path:
        if self == Platform.PS4:
            root = 'PS4/Examples_3'
        elif self == Platform.PS5:
            root = 'Prospero/Examples_3'
        elif self == Platform.Switch:
            root = 'Switch/Examples_3'
        elif self == Platform.XboxS or self == Platform.XboxOne:
            root = 'Xbox/Examples_3'
        else:
            root = 'Examples_3'
        return Path(root)

    def dir(self) -> str:
        if self == Platform.Win10:
            return 'PC_Visual_Studio_2019'
        elif self == Platform.PS4:
            return 'PS4_Visual_Studio_2019'
        elif self == Platform.PS5:
            return 'Prospero_Visual_Studio_2019'
        elif self == Platform.Switch:
            return 'NX_Visual_Studio_2019'
        elif self == Platform.XboxS or self == Platform.XboxOne:
            return 'XBOX_Visual_Studio_2019'
        elif self == Platform.Android:
            return 'Android_VisualStudio2019'
        elif self == Platform.Quest:
            return 'Quest_VisualStudio2019'
        elif self == Platform.Linux:
            return 'SteamOS_CodeLite'
        elif self == Platform.MacOS or self == Platform.IOS:
            return 'macOS_Xcode'
        else:
            raise RuntimeError(f'Invalid platform `{self}`')

    def ext_exe(self, config: str = "Debug") -> str:
        if self == Platform.Win10 or self == Platform.XboxS or self == Platform.XboxOne:
            return 'exe'
        elif self == Platform.IOS or self == Platform.MacOS:
            return 'app'
        elif self == Platform.Android or self == Platform.Quest:
            return 'apk'
        elif self == Platform.Switch:
            if config == "Release":
                return 'nsp'
            else:
                return 'nspd'
        elif self == Platform.PS4 or self == Platform.PS5:
            return 'elf'
        else:
            return ''

    def ext_workspace(self) -> str:
        if self == Platform.MacOS or self == Platform.IOS:
            return 'xcworkspace'
        elif self == Platform.Linux or self == Platform.SteamDeck:
            return 'workspace'
        else:
            return 'sln'

    def shader_lang(self) -> str:
        if self == Platform.Win10:
            return 'DIRECT3D12'
        elif self == Platform.PS4:
            return 'ORBIS'
        elif self == Platform.PS5:
            return 'PROSPERO'
        elif self == Platform.Switch:
            return 'SWITCH'
        elif self == Platform.XboxS:
            return 'SCARLETT'
        elif self == Platform.XboxOne:
            return 'XBOX'
        elif self == Platform.Android: 
            return 'ANDROID_VULKAN'
        elif self == Platform.Quest or self == Platform.Linux:
            return 'VULKAN'
        elif self == Platform.MacOS:
            return 'MACOS'
        elif self == Platform.IOS:
            return 'IOS'
        else:
            raise RuntimeError(f'Invalid platform `{self}`')

    def output_dir(self, device: Device, exe: Path) -> Path:
        if self == Platform.Win10 or self == Platform.MacOS \
                or self == Platform.PS4 or self == Platform.PS5:
            return exe.parent
        elif self == Platform.Android or self == Platform.Quest:
            return exe.parent / 'files'
        elif self == Platform.IOS:
            return exe.parent / 'Library' / 'Application Support'
        elif self == Platform.Switch:
            return exe.parent.parent / 'Contents'
        elif self == Platform.Linux:
            return exe.parent.parent / 'Release'
        elif self == Platform.XboxS or self == Platform.XboxOne:
            assert isinstance(device, Xbox)
            ip = device.get_ip()
            return Path(f'//{ip}/SystemScratch')
        else:
            raise RuntimeError(f'Platform does not have output dir: `{self}`')
    def shader_dir(self, exe: Path) -> Path:
        if self == Platform.IOS:
            return exe / 'CompiledShaders'
        elif self == Platform.MacOS:
            return exe / 'Contents' / 'Resources' / 'CompiledShaders'
        elif self == Platform.Android:
            return exe.parents[4] / 'assets' / 'CompiledShaders'
        elif self == Platform.Switch:
            return exe.parents[1] / 'Contents' / 'CompiledShaders'
        else:
            return exe.parent / 'CompiledShaders'

    def device_name(self) -> str:
        if self == Platform.Win10:
            return 'windows'
        elif self == Platform.PS4:
            return 'orbis'
        elif self == Platform.PS5:
            return 'prospero'
        elif self == Platform.Switch:
            return 'switch'
        elif self == Platform.XboxS or self == Platform.XboxOne:
            return 'xbox'
        elif self == Platform.Android:
            return 'android' 
        elif self == Platform.Quest:
            return 'quest' 
        elif self == Platform.Linux:
            return 'linux'
        elif self == Platform.MacOS:
            return 'macos'
        elif self == Platform.IOS:
            return 'ios'
        else:
            raise RuntimeError(f'Invalid platform `{self}`') 


class Project(Enum):
    Aura = 'Aura'
    Ephemeris = 'Ephemeris'
    RTGI = 'RTGI'
    UnitTests = 'UnitTests'
    VisibilityBuffer = 'VisibilityBuffer'

    @staticmethod
    def all() -> List['Project']:
        return [
            Project.UnitTests,
            Project.Aura,
            Project.Ephemeris,
            Project.RTGI,
            Project.VisibilityBuffer,
        ]

    def root(self, platform: Platform) -> Path:
        return platform.root() / self.dir() / platform.dir()

    def src(self, platform: Platform) -> Path:
        return platform.root() / self.dir() / 'src'

    def resources(self, platform: Platform) -> Path:
        if self == Project.Ephemeris:
            raise RuntimeError('Ephemeris does not have resources')
        elif self == Project.UnitTests:
            sub_dir = 'UnitTestResources'
        else:
            sub_dir = 'Resources'
        return platform.root() / self.dir() / sub_dir

    def exes(self, platform: Platform, config: str, matching: Optional[str] = None) -> List[Path]:
        files = files_with_ext(platform.ext_exe(config), self.root(platform))
        if matching is not None:
            matches = matching.split('|')
            result = [f for f in files if any(x in f.name for x in matches)]
        else:
            result = files
        
        if platform == Platform.Android:
            return [x for x in result if 'intermediates' in str(x)]
        elif platform == Platform.XboxOne or platform == Platform.XboxS:
            v = 'XboxOne' if platform == Platform.XboxOne else 'Scarlett'
            return [x for x in result if v in str(x) and 'Loose' in str(x)]
        elif platform == Platform.MacOS or platform == Platform.IOS:
            is_ios = platform == Platform.IOS
            return [x for x in result if ('iOS' in str(x)) == is_ios]
        else:
            return result

    def workspace(self, platform: Platform) -> Path:
        if self != Project.UnitTests and (platform == Platform.MacOS or platform == Platform.IOS):
            # On macOS, Aura/Ephemeris/RTGI/VisibilityBuffer use `xcodeproj` extension
            # instead of `xcworkspace` used by `UnitTests`, so we do that here.
            ws = files_with_ext('xcodeproj', self.root(platform))
        else:
            # Otherwise we can just look for the workspace extension
            ws = files_with_ext(platform.ext_workspace(), self.root(platform))
        if not ws:
            raise RuntimeError(f'Could not find workspace file for `{self}` | `{platform}`')
        else:
            return ws[0]

    def dir(self) -> str:
        if self == Project.Aura:
            return 'Aura'
        elif self == Project.Ephemeris:
            return 'Ephemeris'
        elif self == Project.RTGI:
            return 'RTGI'
        elif self == Project.UnitTests:
            return 'Unit_Tests'
        elif self == Project.VisibilityBuffer:
            return 'Visibility_Buffer'
        else:
            raise RuntimeError(f'Invalid project `{self}`')


class TestResult(object):
    def __init__(self, name: str, gpu: str, status: str, begin: float):
        self.name = name
        self.gpu = gpu
        self.status = status
        self.time_taken = time.time() - begin


class TestResults(object):
    def __init__(self, successes: List[TestResult], failures: List[TestResult], benches: List[BenchResult], begin: float):
        self.successes = successes
        self.failures = failures
        self.benches = benches
        self.time_taken = time.time() - begin

    def print(self):
        if self.successes:
            print("Successful tests list:")
            for r in self.successes:
                if r.gpu:
                    print(r.name, r.gpu, 'in', format_time(r.time_taken))
                else:
                    print(r.name, 'in', format_time(r.time_taken))

        if self.failures:
            print("Failed tests list:")
            for r in self.failures:
                if r.gpu:
                    print(r.name, r.gpu, r.status, 'in', format_time(r.time_taken))
                else:
                    print(r.name, r.status, 'in', format_time(r.time_taken))

        print('Completed in', format_time(self.time_taken))


class TestAssetPipeline(Test):
    def __init__(
        self,
        platform: Platform,
        copy_skybox_textures: bool = False,
        copy_cooked_stormtrooper: bool = False,
        verify_asset_pipeline_output: bool = True,
    ):
        assert platform.is_pc(), 'TestAssetPipeline is only for PC platforms'
        self.successes = []
        self.failures = []
        self.platform = platform
        self.copy_skybox_textures = copy_skybox_textures
        self.copy_cooked_stormtrooper = copy_cooked_stormtrooper
        self.verify_asset_pipeline_output = verify_asset_pipeline_output

    def name(self) -> str:
        return 'AssetPipeline'

    def exe(self) -> Path:
        cmd = 'AssetPipelineCmd'
        if self.platform == Platform.MacOS:
            sub_dir = 'Apple/Bin'
        else:
            if self.platform == Platform.Win10:
                cmd = f'{cmd}.exe'
                sub_dir = 'Win64/x64'
            else:
                sub_dir = 'Linux/Bin'

        return Path(f'Common_3/Tools/AssetPipeline/{sub_dir}/Release/{cmd}')

    def res_root(self, relative=False) -> Path:
        if relative:
            return Path(os.path.relpath(Project.UnitTests.resources(self.platform), self.exe())[1:])
        else:
            return Project.UnitTests.resources(self.platform)

    def processed_root(self, relative=False) -> Path:
        return self.res_root(relative) / 'ProcessedFiles'

    def art_root(self, relative=False) -> Path:
        if relative:
            return Path(os.path.relpath(Path('Art'), self.exe())[1:])
        else:
            return Path('Art')

    def run(self):
        exe = self.exe()
        log = exe.with_suffix('.log')
        leaks = exe.with_suffix('.memleaks')
        res_root = self.res_root()
        processed_root = self.processed_root()

        if not exe.exists():
            raise RuntimeError('Please compile AssetPipeline before testing')

        # create dirs (the easy way)
        (res_root / 'ZipFiles').mkdir(parents=True, exist_ok=True)
        (processed_root / 'Textures').mkdir(parents=True, exist_ok=True)
        (processed_root / 'Meshes').mkdir(parents=True, exist_ok=True)
        (processed_root / 'Animation' / 'stormtrooper' / 'animations')\
            .mkdir(parents=True, exist_ok=True)

        if self.copy_skybox_textures:
            self.do_copy_skybox_textures()

        # NOTE: We normally want to fail tests by `raise`ing an exception,
        # but in the case of AssetPipeline we want to copy cooked stormtrooper
        # assets after tests regardless if they succeeded. If copying fails then
        # the error is raised there explicitly, otherwise previous error is raised (if any)
        for label, command in self.commands():
            log.unlink(missing_ok=True)
            leaks.unlink(missing_ok=True)

            begin = time.time()
            r = execute(command, check=False)

            # TODO: AssetPipeline sanitizer?
            if not check_test(r, self.platform, is_sanitizer=False):
                self.failures.append(TestResult(label, '', 'Sanitizer errors', begin))
                continue

            if detect_memory_leaks(log):
                self.failures.append(TestResult(label, '', 'Memory leaks', begin))
                continue

            self.successes.append(TestResult(label, '', 'success', begin))

        if self.copy_cooked_stormtrooper:
            self.do_copy_cooked_stormtrooper()

        if self.verify_asset_pipeline_output:
            begin = time.time()
            print("Verifying asseting pipeline")
            if(self.verify_asset_pipeline_textures_output()):
                self.successes.append(TestResult("Verify Asset Pipeline", '', 'success', begin))
            else:
                self.failures.append(TestResult("Verify Asset Pipeline", '', 'failure', begin))

    def do_copy_skybox_textures(self):
        res_root = self.res_root()
        textures = [
            "Skybox_right1",
            "Skybox_left2",
            "Skybox_top3",
            "Skybox_bottom4",
            "Skybox_front5",
            "Skybox_back6",
        ]
        for tex in textures:
            src = res_root / 'Textures' / tex
            dst = res_root / 'Textures' / 'Skybox' / tex
            for kind in ['dds', 'ktx']:
                begin = time.time()
                try:
                    shutil.copyfile(
                        (src / kind / tex).with_suffix('.tex'),
                        dst.with_suffix(f'.{kind}')
                    )
                except Exception as e:
                    print(f"Error Copying `{src} -> `{dst}`")
                    print(e)
                    self.failures.append(TestResult(
                        f'CopySkyboxTexture - {tex}',
                        '',
                        str(e),
                        begin
                    ))

    def do_copy_cooked_stormtrooper(self):
        begin = time.time()
        try:
            shutil.copytree(
                self.res_root() / 'Animation' / 'stormtrooper',
                self.processed_root() / 'Animation' / 'stormtrooper',
                dirs_exist_ok=True
            )
        except Exception as e:
            print(f"Couldn't copy stormtrooper converted files to test UT28_Skinning")
            print(e)
            self.failures.append(TestResult(
                'CopyProcessedAnimationFiles',
                '',
                str(e),
                begin
            ))

    def verify_asset_pipeline_textures_output(self) -> bool:
        #Verifies the generated files against pre generated hashes
        from Jenkins.PyGenerateHashFile import GenerateHashesForDir
        res_root = self.res_root()
        dds_output_path = res_root / 'Textures' / 'Testing' / 'Processed' / 'dds'
        ktx_output_path = res_root / 'Textures' / 'Testing' / 'Processed' / 'ktx'
        dds_compressed_output_path = dds_output_path / 'Compressed'
        ktx_compressed_output_path = ktx_output_path / 'Compressed'

        try:
            from Jenkins.AssetPipelineTestHashes import dds_hashes, ktx_hashes, dds_compressed_hashes, ktx_compressed_hashes
        except ModuleNotFoundError:
            print("Failed to verify output assets. Generated Hashes not found")
            return False

        generated_dds_hashes = GenerateHashesForDir(dds_output_path)
        generated_ktx_hashes = GenerateHashesForDir(ktx_output_path)
        generated_dds_compressed_hashes = GenerateHashesForDir(dds_compressed_output_path)
        generated_ktx_compressed_hashes = GenerateHashesForDir(ktx_compressed_output_path)

        compare_items = [
            (generated_dds_hashes, dds_hashes, "DDS"),
            (generated_ktx_hashes, ktx_hashes, "KTX"),
            (generated_dds_compressed_hashes, dds_compressed_hashes, "DDS Compressed"),
            (generated_ktx_compressed_hashes, ktx_compressed_hashes, "KTX Compressed"),
        ]

        for item in compare_items:
            if len(item[0]) != len(item[1]):
                print("Mismatch in Hashes for ", item[2])
                return False
            else:
                for file, hash in item[0].items():
                    if (hash != item[1][file]):
                        print("Mismatch in Hashes for file ", file, item[2])
                        return False

        return True

    def commands(self) -> List[Tuple[str, List[Union[str, PathLike]]]]:
        exe = self.exe()
        art = self.art_root(relative=True)
        res_root = self.res_root(relative=True)
        processed_root = res_root / 'ProcessedFiles'
        return [
            ('Process Animations', [
                exe,
                '-pa',
                '--input',
                art / 'Meshes' / 'GLTF' / 'stormtrooper',
                '--output',
                processed_root / 'Animation',
                '--force',
                '--recursive'
            ]),
            ('Process Textures', [
                exe,
                '-pt',
                '--input',
                res_root / 'Textures',
                '--output',
                processed_root / 'Textures',
                '--force',
                '--in-dds',
                '--out-ktx' if self.platform == Platform.MacOS else '--out-dds'
            ]),
            ('Process GLTF', [
                exe,
                '-pgltf',
                '--input',
                art / 'Meshes' / 'GLTF',
                '--output',
                processed_root / 'Meshes',
                '--force',
                '--recursive'
            ]),
            ('Test Process Texture DDS', [
                exe,
                '-pt',
                '--input-file',
                res_root / 'Textures' / 'TheForge.png',
                '--output',
                processed_root / 'Textures',
                '--force',
                '--out-dds'
            ]),
            ('Test Process Texture KTX', [
                exe,
                '-pt',
                '--input-file',
                res_root / 'Textures' / 'TheForge.png',
                '--output',
                processed_root / 'Textures',
                '--force',
                '--out-ktx'
            ]),
            ('Write Zip', [
                exe,
                '-pwza',
                '--input',
                processed_root,
                '--output',
                processed_root / 'ZipFiles',
                '--name',
                '28-ArchiveFileSystem.buny',
                '--force'
            ]),
            ('Test Process Texture DDS RGBA8', [
                exe,
                '-pt',
                '--input-file',
                res_root / 'Textures' / 'Testing' / 'test_image_rgba8_srgb.png',
                '--output',
                res_root / 'Textures' / 'Testing' / 'Processed' / 'dds',
                '--force',
                '--out-dds'
            ]),
            ('Test Process Texture DDS RGB8', [
                exe,
                '-pt',
                '--input-file',
                res_root / 'Textures' / 'Testing' / 'test_image_rgb8_srgb.png',
                '--output',
                res_root / 'Textures' / 'Testing' / 'Processed' / 'dds',
                '--force',
                '--out-dds'
            ]),
            ('Test Process Texture DDS RGBA8 Linear', [
                exe,
                '-pt',
                '--input-file',
                res_root / 'Textures' / 'Testing' / 'test_image_rgba8_unorm.png',
                '--output',
                res_root / 'Textures' / 'Testing' / 'Processed' / 'dds',
                '--force',
                '--out-dds',
                '--in-linear'
            ]),
            ('Test Process Texture DDS RGB8 Linear', [
                exe,
                '-pt',
                '--input-file',
                res_root / 'Textures' / 'Testing' / 'test_image_rgb8_unorm.png',
                '--output',
                res_root / 'Textures' / 'Testing' / 'Processed' / 'dds',
                '--force',
                '--out-dds',
                '--in-linear'
            ]),
            ('Test Process Texture DDS RA8 Linear', [
                exe,
                '-pt',
                '--input-file',
                res_root / 'Textures' / 'Testing' / 'test_image_ra8_unorm.png',
                '--output',
                res_root / 'Textures' / 'Testing' / 'Processed' / 'dds',
                '--force',
                '--out-dds',
                '--in-linear'
            ]),
            ('Test Process Texture DDS R8 Linear', [
                exe,
                '-pt',
                '--input-file',
                res_root / 'Textures' / 'Testing' / 'test_image_r8_unorm.png',
                '--output',
                res_root / 'Textures' / 'Testing' / 'Processed' / 'dds',
                '--force',
                '--out-dds',
                '--in-linear'
            ]),
            ('Test Process Texture DDS BC1 RGB8_UNORM', [
                exe,
                '-pt',
                '--input-file',
                res_root / 'Textures' / 'Testing' / 'test_image_rgb8_unorm.png',
                '--output',
                res_root / 'Textures' / 'Testing' / 'Processed' / 'dds' / 'Compressed',
                '--force',
                '--out-dds',
                '--bc'
            ]),
            ('Test Process Texture DDS BC1 RGB8_SRGB', [
                exe,
                '-pt',
                '--input-file',
                res_root / 'Textures' / 'Testing' / 'test_image_rgb8_srgb.png',
                '--output',
                res_root / 'Textures' / 'Testing' / 'Processed' / 'dds' / 'Compressed',
                '--force',
                '--out-dds',
                '--bc1'
            ]),
            ('Test Process Texture DDS BC3 RGBA8_UNORM', [
                exe,
                '-pt',
                '--input-file',
                res_root / 'Textures' / 'Testing' / 'test_image_rgba8_unorm.png',
                '--output',
                res_root / 'Textures' / 'Testing' / 'Processed' / 'dds' / 'Compressed',
                '--force',
                '--out-dds',
                '--bc'
            ]),
            ('Test Process Texture DDS BC3 RGBA8_SRGB', [
                exe,
                '-pt',
                '--input-file',
                res_root / 'Textures' / 'Testing' / 'test_image_rgb8_srgb.png',
                '--output',
                res_root / 'Textures' / 'Testing' / 'Processed' / 'dds' / 'Compressed',
                '--force',
                '--out-dds',
                '--bc3'
            ]),
            ('Test Process Texture DDS BC4 R8_UNORM', [
                exe,
                '-pt',
                '--input-file',
                res_root / 'Textures' / 'Testing' / 'test_image_r8_unorm.png',
                '--output',
                res_root / 'Textures' / 'Testing' / 'Processed' / 'dds' / 'Compressed',
                '--force',
                '--out-dds',
                '--bc'
            ]),
            ('Test Process Texture DDS BC4 R8_SRGB', [
                exe,
                '-pt',
                '--input-file',
                res_root / 'Textures' / 'Testing' / 'test_image_r8_srgb.png',
                '--output',
                res_root / 'Textures' / 'Testing' / 'Processed' / 'dds' / 'Compressed',
                '--force',
                '--out-dds',
                '--bc4'
            ]),
            ('Test Process Texture DDS BC5 RA8_UNORM', [
                exe,
                '-pt',
                '--input-file',
                res_root / 'Textures' / 'Testing' / 'test_image_ra8_unorm.png',
                '--output',
                res_root / 'Textures' / 'Testing' / 'Processed' / 'dds' / 'Compressed',
                '--force',
                '--out-dds',
                '--bc'
            ]),
            ('Test Process Texture DDS BC5 RA8_SRGB', [
                exe,
                '-pt',
                '--input-file',
                res_root / 'Textures' / 'Testing' / 'test_image_ra8_srgb.png',
                '--output',
                res_root / 'Textures' / 'Testing' / 'Processed' / 'dds' / 'Compressed',
                '--force',
                '--out-dds',
                '--bc5'
            ]),
            ('Test Process Texture KTX RGBA8', [
                exe,
                '-pt',
                '--input-file',
                res_root / 'Textures' / 'Testing' / 'test_image_rgba8_srgb.png',
                '--output',
                res_root / 'Textures' / 'Testing' / 'Processed' / 'ktx',
                '--force',
                '--out-ktx'
            ]),
            ('Test Process Texture KTX RGB8', [
                exe,
                '-pt',
                '--input-file',
                res_root / 'Textures' / 'Testing' / 'test_image_rgb8_srgb.png',
                '--output',
                res_root / 'Textures' / 'Testing' / 'Processed' / 'ktx',
                '--force',
                '--out-ktx'
            ]),
            ('Test Process Texture KTX RGBA8 Linear', [
                exe,
                '-pt',
                '--input-file',
                res_root / 'Textures' / 'Testing' / 'test_image_rgba8_unorm.png',
                '--output',
                res_root / 'Textures' / 'Testing' / 'Processed' / 'ktx',
                '--force',
                '--out-ktx',
                '--in-linear'
            ]),
            ('Test Process Texture KTX RGB8 Linear', [
                exe,
                '-pt',
                '--input-file',
                res_root / 'Textures' / 'Testing' / 'test_image_rgb8_unorm.png',
                '--output',
                res_root / 'Textures' / 'Testing' / 'Processed' / 'ktx',
                '--force',
                '--out-ktx',
                '--in-linear'
            ]),
            ('Test Process Texture KTX RA8 Linear', [
                exe,
                '-pt',
                '--input-file',
                res_root / 'Textures' / 'Testing' / 'test_image_ra8_unorm.png',
                '--output',
                res_root / 'Textures' / 'Testing' / 'Processed' / 'ktx',
                '--force',
                '--out-ktx',
                '--in-linear'
            ]),
            ('Test Process Texture KTX R8 Linear', [
                exe,
                '-pt',
                '--input-file',
                res_root / 'Textures' / 'Testing' / 'test_image_r8_unorm.png',
                '--output',
                res_root / 'Textures' / 'Testing' / 'Processed' / 'ktx',
                '--force',
                '--out-ktx',
                '--in-linear'
            ]),
            ('Test Process Texture KTX RGBA8 ASTC4x4', [
                exe,
                '-pt',
                '--input-file',
                res_root / 'Textures' / 'Testing' / 'test_image_rgba8_srgb.png',
                '--output',
                res_root / 'Textures' / 'Testing' / 'Processed' / 'ktx' / 'Compressed',
                '--force',
                '--out-ktx',
                '--astc'
            ]),
            ('Test Process Texture KTX RGBA8 ASTC8x8', [
                exe,
                '-pt',
                '--input-file',
                res_root / 'Textures' / 'Testing' / 'test_image_rgba8_unorm.png',
                '--output',
                res_root / 'Textures' / 'Testing' / 'Processed' / 'ktx' / 'Compressed',
                '--force',
                '--out-ktx',
                '--astc8x8'
            ]),
            ('Test Process Texture DDS -> DDS Cubemap BC3', [
                exe,
                '-pt',
                '--input-file',
                res_root / 'Textures' / 'Testing' / 'LA_Helipad3D_fromdds.dds',
                '--output',
                res_root / 'Textures' / 'Testing' / 'Processed' / 'dds' / 'Compressed',
                '--force',
                '--out-dds',
                '--bc'
            ]),
            ('Test Process Texture DDS -> KTX Cubemap ASTC', [
                exe,
                '-pt',
                '--input-file',
                res_root / 'Textures' / 'Testing' / 'LA_Helipad3D_fromdds.dds',
                '--output',
                res_root / 'Textures' / 'Testing' / 'Processed' / 'ktx' / 'Compressed',
                '--force',
                '--out-ktx',
                '--astc'
            ]),
            ('Test Process Texture KTX -> DDS Cubemap BC', [
                exe,
                '-pt',
                '--input-file',
                res_root / 'Textures' / 'Testing' / 'LA_Helipad3D_fromktx.ktx',
                '--output',
                res_root / 'Textures' / 'Testing' / 'Processed' / 'dds' / 'Compressed',
                '--force',
                '--out-dds',
                '--bc'
            ]),
            ('Test Process Texture KTX -> KTX Cubemap ASTC', [
                exe,
                '-pt',
                '--input-file',
                res_root / 'Textures' / 'Testing' / 'LA_Helipad3D_fromktx.ktx',
                '--output',
                res_root / 'Textures' / 'Testing' / 'Processed' / 'ktx' / 'Compressed',
                '--force',
                '--out-ktx',
                '--astc'
            ]),
        ]


class TestExample(Test):
    def __init__(
        self,
        platform: Platform,
        exe: Path,
        n_frames: int = 0,
        print_logs: bool = True,
        is_sanitizer: bool = False,
        device: Optional[Device] = None,
    ):
        self.platform = platform
        self.exe = exe
        self.device = device or platform.device()
        self.print_log = print_logs
        self.is_sanitizer = is_sanitizer
        self.is_benchmark = n_frames > 0
        self.output_dir = None
        if n_frames < 0:
            self.args = '--no-auto-exit'
        elif n_frames > 0:
            self.args = f'-b {n_frames}'
        else:
            self.args = ''

        self.active_gpu_config_lines = []
        self.active_gpu_config = """#
#<vendor_id>, <model_id>,<preset>,<device_name>, <revision_id>
0x10de; 0x1b80; Ultra; Nvidia Geforce GTX 1080; 0xa1
0x10de; 0x1402; Medium; Nvidia Geforce GTX 950; 0xa1
0x1002; 0x67df; High; Radeon (TM) RX 480 Graphics; 0xc7
0x1002; 0x687f; High; Radeon RX Vega; 0xc3
0x1002; 0x699f; Medium; Radeon RX550/550 Series; 0xc7
0x8086; 0x5912; Low; Intel(R) HD Graphics 630; 0x4
"""

    def name(self) -> str:
        return self.exe.stem

    def run(self):
        test_gpu_configs = False

        self.output_dir = self.platform.output_dir(self.device, self.exe)
        leaks = (self.output_dir / self.exe.name).with_suffix('.memleaks')
        log = (self.output_dir / self.exe.name).with_suffix('.log')

        leaks.unlink(missing_ok=True)
        log.unlink(missing_ok=True)

        success = True
        try:
            self.device.setup_test(is_sanitizer=self.is_sanitizer)
            self.device.install(self.exe)
            if test_gpu_configs and self.platform == Platform.Win10 and 'hlslparser' not in self.exe.name:
                success = self.test_gpu_configs(Project.UnitTests, log, leaks)
            else:
                r = self.device.run(self.exe, self.args)
                success = check_test(r, self.platform, self.is_sanitizer)
        except Exception as e:
            self.device.crash_dump(self.exe)
            self.device.kill(self.exe)
            raise
        finally:
            if self.print_log and log.exists():
                print(log.read_text())
            self.device.teardown_test()

        if test_gpu_configs:
            if not success:
                raise RuntimeError('GPUConfig tests failed')
        else:
            if not success:
                raise RuntimeError('Sanitizer checks failed')

            if detect_memory_leaks(leaks):
                raise RuntimeError(f'Detected memory leaks: `{leaks}`')

    def bench_result(self) -> Optional[BenchResult]:
        if not self.is_benchmark or self.output_dir is None:
            return None

        name = self.name()
        profiles = files_with_ext('profile', self.output_dir, max_depth=0)
        target = [p for p in profiles if name in p]
        if not target:
            return None

        target.sort(reverse=True)
        return BenchResult(name, target[0], target[0].read_text())

    def test_gpu_configs(self, project: Project, log: Path, leaks: Path) -> bool:
        index = 0
        gpu = self.select_active_gpu_config(project, index)
        success = True
        leaks_detected = False

        while gpu['running']:
            # leaks.unlink(missing_ok=True)
            # log.unlink(missing_ok=True)

            r = self.device.run(self.exe, self.args)

            if not check_test(r, self.platform, self.is_sanitizer):
                success = False

            if detect_memory_leaks(leaks):
                leaks_detected = True

            if self.print_log and log.exists():
                print(log.read_text())

            # AppendToLogFilename(origFilename.split(".")[0] + ".log", resultGpu['line'].split(";")[3])

            index += 1
            gpu = self.select_active_gpu_config(project, index)

        return success and not leaks_detected

    def select_active_gpu_config(self, project: Project, index: int) -> dict:
        """
        projRootFolder should be one of those:
            -Unit_Tests
            -Aura
            -VisibilityBuffer
        This function will mark the first available gpu config as used (this should be called after a run)
        It returns false if there are no GPUs left to test, true otherwise
        If No GPUs are left then it will recover the file
        """
        if 'Ephemeris' in self.exe.name:
            filename = Path('./../Custom-Middleware/Ephemeris/src/EphemerisExample/GPUCfg/activeTestingGpu.cfg')
        else:
            filename = project.src(self.platform) / self.exe.name / 'GPUCfg' / 'activeTestingGpu.cfg'

        # create active gpu config if it doesn't exist
        # this is only valid for our internal testing rig
        # this way we can commit activeTestGpu files
        if not filename.exists():
            filename.parent.mkdir(parents=True, exist_ok=True)
            with open(filename, "w") as f:
                f.write(self.active_gpu_config)

        removed = False
        found = False
        line = ""
        with open(filename, 'r') as f:
            lines = f.readlines()
            if index == 0:
                self.active_gpu_config_lines = []
                for i, line in enumerate(lines):
                    self.active_gpu_config_lines.append(line)
                    if not line.startswith('#'):
                        return {'running': True, 'line': line}

            for i, line in enumerate(lines):
                if not line.strip():
                    continue
                if not line.startswith('#') and not removed:
                    lines[i] = line.replace(line, f'# {line}')
                    removed = True
                    continue
                if removed and not line.startswith('#'):
                    print("Found line", line)
                    line = line
                    found = True
                    break

            if found:
                f.seek(0)
                for line in lines:
                    f.write(line)
            else:
                f.seek(0)
                f.truncate()
                for line in self.active_gpu_config_lines:
                    f.write(line)

        # if we are done then we can remove the file
        if not found and filename.exists():
            filename.unlink(missing_ok=True)

        return {'running': found, 'line': line}


class TestReloadServer(TestExample):
    def __init__(
        self,
        platform: Platform,
        exe: Path,
        print_logs: bool = True,
        is_sanitizer: bool = False,
        device: Optional[Device] = None,
    ):
        super().__init__(
            platform,
            exe,
            n_frames=0,
            print_logs=print_logs,
            is_sanitizer=is_sanitizer,
            device=device,
        )

    def name(self) -> str:
        return 'ReloadServer'

    def bench_result(self) -> Optional[BenchResult]:
        return None

    def run(self):
        execute([sys.executable, str(SERVER_ROOT / 'ReloadServer.py'), '--kill'], capture=False)
        time.sleep(2.0)
        child = execute([sys.executable, str(SERVER_ROOT / 'ReloadServer.py')], wait=False, capture=False)
        # modify the shader
        shader_path = SHADER_ROOT / 'Basic.frag.fsl'
        updated_shader_path = SHADER_ROOT / 'ReloadServerTestShader.frag.fsl'

        original = shader_path.read_text()
        modified = updated_shader_path.read_text()
        shader_path.write_text(modified)

        utPath = self.exe.parent
        if self.platform == Platform.Switch:
            utPath = utPath.parent / "Contents"
        if self.platform == Platform.Android:
            self.device.isRecording = False
        try:
            super().run()
        finally:
            child.send_signal(signal.SIGTERM)
            child.wait()
            shader_path.write_text(original)
            log = self.device.get_log_path(self.exe) if self.platform == Platform.IOS or self.platform == Platform.Android else (self.output_dir / self.exe.name).with_suffix('.log')
            if log.exists():
                log_content = log.read_text()
                assert 'ReloadServer recompile success!' in log_content, 'Reload server fails to recompile'
                updated_log = 'Updated shader ' + self.platform.shader_lang() + '/basic.frag'
                assert updated_log in log_content , 'No updated shaders'
                config = 'Release'
                resPath = utPath.resolve() if self.platform != Platform.IOS else utPath.resolve() / 'Documents'
                if self.platform == Platform.Android:
                    resPath = utPath.resolve() / 'files'
                assert TestScreenshots(os.getcwd(), str(resPath), config, self.platform.device_name()), "Screen shots test failed"


class PC(Device):
    def __init__(self, platform: Platform):
        assert platform.is_pc(), 'PC must be created with one of PC, MacOS, Linux'
        self.platform = platform

    def setup(self):
        if self.platform == Platform.MacOS:
            shutil.rmtree(self.dump_dir_macos(), ignore_errors=True)

    def run(self, exe: Path, args: str) -> ProcessResult:
        if self.platform == Platform.MacOS:
            cmd = str(Path(exe.name) / 'Contents' / 'MacOS' / exe.stem)
            if args:
                cmd = [cmd] + args.split()
        elif self.platform == Platform.Linux:
            vk_bin = Path.cwd() / VULKAN_SDK / 'bin' / 'Linux'
            cmd = ['gdb', '-q']
            cmd += ['-ex', f'set env VK_LAYER_PATH={vk_bin}']
            cmd += ['-ex', f'set env LD_LIBRARY_PATH={vk_bin}:$LD_LIBRARY_PATH']
            cmd += ['-ex', 'r', '-ex', 'bt', '-ex', 'print $_exitcode', '-batch', '-return-child-result', '--args', str(exe.name)]
            cmd += args.split()
        else:
            cmd = f'{exe} {args}'

        return execute(
            cmd,
            capture=False,
            cwd=exe.parent,
            timeout=MAX_IDLE_TIME,
        )

    def crash_dump(self, exe: Path):
        if self.platform == Platform.MacOS:
            self.crash_dump_macos(exe)

    def dump_dir_macos(self) -> Path:
        assert self.platform == Platform.MacOS, 'This method is only for MacOS'
        return Path.home() / 'Library' / 'Logs' / 'DiagnosticReports'

    def crash_dump_macos(self, exe: Path):
        # It takes a bit of time to generate a crash report.
        # Try every second, for 20 times. Worst case, we wait 20 seconds.
        i = 0
        loaded = False
        dump_dir = self.dump_dir_macos()
        while not loaded and i < 20:
            if dump_dir.exists():
                for path in dump_dir.iterdir():
                    try:
                        if path.is_file() and path.stem == exe.stem and path.suffix == '.crash':
                            log = path.read_text()
                            begin = log.find('Crashed:') - 9
                            end = log.find('\n\n', begin)
                            log = log[begin:end]
                            print("***\nCrash Report\n***")
                            print(log)
                            loaded = True
                            break
                    except Exception as e:
                        print(f"Failed to print {path} due to {e}")

            time.sleep(1)
            i += 1

        if not loaded:
            print("Failed to load crash report file")


class PS4(Device):
    def __init__(self):
        self.sanitizer_arg = ''

    def setup_test(self, is_sanitizer: bool):
        if is_sanitizer:
            self.sanitizer_arg = 'UBSAN_OPTIONS=ps4_break_on_error=true '

    def run(self, exe: Path, args: str) -> ProcessResult:
        return execute(
            f'orbis-run /elf \"{exe}\" {self.sanitizer_arg}{args}',
            timeout=MAX_IDLE_TIME,
        )

    def kill(self, exe: Path):
        pass

    def crash_dump(self, exe: Path):
        def sort_dumps_key(d: Path) -> int:
            x = str(d)
            if '0x' in x[len(x) - 10:]:
                return int(x[len(x) - 10:], 16)
            else:
                return int(x[len(x) - 10:])

        ip = PS4.get_ip_from_cache()
        if ip is None:
            return

        pid = PS4.get_process_id_from_log(exe)
        if pid is None:
            return

        # Get core dump
        dump_root = Path('O:\\') / ip / 'data' / 'sce_coredumps'
        if not dump_root.exists():
            return
        dump_dirs = [p for p in dump_root.iterdir() if p.is_dir()]
        dump_dirs.sort(key=sort_dumps_key, reverse=True)
        latest_dumps = dump_dirs[:5]
        for dump_dir in latest_dumps:
            dumps = list(dump_dir.glob("*.orbisdmp"))
            if dumps:
                dump_pid = int(dumps[0].name[23:31], base=16)
                if dump_pid == pid:
                    # Analyze core dump
                    PS5.analyze_dump(dumps[0], ps5=False)
                    return

    @staticmethod
    def get_ip_from_cache() -> Optional[str]:
        orbis_server = ElementTree.parse(LOCAL_APPDATA / 'SCE' / 'ORTM' / 'Server.xml')
        cache_data = orbis_server.getroot().find("Cache").find("CacheData")
        for item in cache_data.findall("item"):
            if item.find("Default").text == "1":
                return item.find("Host").text
        print(f'Failed to extract PS4 target IP from `{orbis_server}`')
        return None

    @staticmethod
    def get_process_id_from_log(exe: Path):
        log_path = exe.with_suffix('.log')
        try:
            log = log_path.read_text()
        except:
            print(f'Failed to read PS4 log file at `{log_path}`')
            return None

        pid = log.find("Process ID: ")
        if pid >= 0:
            return int(log[pid + 12: pid + 20], base=16)
        else:
            print(f'Failed to extract PS4 process ID from log: `{log}`')
            return None


class PS5(Device):
    def run(self, exe: Path, args: str) -> ProcessResult:
        return execute(
            f'prospero-run /debug /elf \"{exe}\" {args}',
            timeout=MAX_IDLE_TIME,
            capture=False,
        )

    def kill(self, exe: Path):
        execute(f'prospero-ctrl process kill /process:{exe.name}', capture=False)

    def crash_dump(self, exe: Path):
        # Get core dump
        dump_dir = exe.parent / 'coredump'
        r = execute(f'prospero-ctrl process-dump trigger {exe.name} {dump_dir}', check=False, capture=False)
        if r.code != 0:
            return
        dumps = list(dump_dir.glob("*.prosperodmp"))
        if not dumps:
            return
        # Analyze core dump and print
        PS5.analyze_dump(dumps[0], ps5=True)

    # This is a bit ugly, but it's not worth another whole class
    @staticmethod
    def analyze_dump(dump: Path, ps5: bool):
        subdir, cmd = ('Prospero', 'prospero-coreview') if ps5 else ('ORBIS', 'orbis-coreview.exe')
        script = Path(f"{subdir}_coreview_temp_script.txt")
        script.write_text(f'corefile load {dump.absolute()}\nthread list\nprocess analysis\nstack list\n.quit')
        coreview = SCE_SDK / subdir / 'Tools' / 'Debugger' / 'bin' / 'x64' / cmd
        r = execute(f'{coreview} --nologo --script {script}', check=False)
        script.unlink()
        if r.returncode == 0:
            print("\n***\nCrash Log\n***\n")
            print(f"Dump file path: {dump}")
            print(r.stdout.decode('utf16'))


class Switch(Device):
    def run(self, exe: Path, args: str) -> ProcessResult:
        tools = NINTENDO_SDK / 'Tools' / 'CommandLineTools'
        #ctrl = tools / 'ControlTarget.exe'
        #read_log = execute(f'{ctrl} read-log', wait=False)
        timeout = MAX_IDLE_TIME
        if "Debug" in str(exe.absolute()):
            # Add additional time for debug builds
            timeout += 30

        try:
            return execute([
                str(tools / 'RunOnTarget.exe'),
                f'{exe.absolute()}',
                '--failure-timeout',
                str(timeout),
                '--pattern-failure-exit',
                '\"Assert|Break|Panic|Halt|Fatal|GpuCoreDumper\"',
                '--',
                f'{Switch.dump_dir()}',
                *args.split()
            ], timeout=timeout, cwd=Path.cwd())
        finally:
            #read_log.send_signal(signal.SIGTERM)
            #read_log.wait()
            pass

    def kill(self, exe: Path):
        tools = NINTENDO_SDK / 'Tools' / 'CommandLineTools'
        execute([
            str(tools / 'ControlTarget.exe'),
            'terminate'
        ])
        # NOTE: Resetting the switch disconnects internet which is needed for ReloadServer on Switch
        # execute([
        #     str(tools / 'ControlTarget.exe'),
        #     'reset'
        # ])

    def crash_dump(self, exe: Path):
        # TODO: Look into why this fails
        return
        print("***\nStack Trace\n***")
        nss = exe.with_suffix('.nss').absolute()
        # Usually each component is split with `/`, but the line is too long in this case
        addr2line = NINTENDO_SDK / 'Compilers/NX/nx/aarch64/bin/aarch64-nintendo-nx-elf-addr2line.exe'
        dump = Switch.dump_dir() / f'{exe.stem}_stack_trace.txt'
        for line in dump.read_text().splitlines():
            offset = line.strip()
            if offset == "??":
                print("?? (unknown symbol)")
            else:
                execute(f'{addr2line} -a -f -C -i -p -e {nss} {offset}')
        print("\n\n")

    @staticmethod
    def dump_dir() -> Path:
        return Path.home() / "PyBuildSwitchDumps"


class Xbox(Device):
    def __init__(self):
        self.ip = ''
        self.app = ''
        self.home = ''
        self.dump_file = None

    def setup(self):
        ip = self.get_ip()
        xbconfig = XBOX_GDK / 'bin' / 'xbconfig.exe'
        self.cleanup_shared_files()

        execute([
            str(xbconfig),
            'EnableKernelDebugging=true',
            f'/X{ip}'
        ])

        execute([
            str(xbconfig),
            'CrashDumpType=mini',
            f'/X{ip}'
        ])

    def cleanup(self):
        #self.copy_dumps_to_host_pc()
        self.cleanup_shared_files()

    def install(self, exe: Path):
        if exe.stem in self.app:
            return

        out = execute([
            str(XBOX_GDK / 'bin' / 'xbapp.exe'),
            'registernetworkshare',
            str(exe.parent)
        ]).stdout_str()

        for item in out.splitlines():
            if "Game" in item:
                self.app = item.strip()
                print(f'Successfully registered: {self.app}')
                return self.app

        raise RuntimeError(f'Failed to detect app name in Xbox registernetworkshare output `{out}`')

    def run(self, exe: Path, args: str) -> ProcessResult:
        if not self.app:
            raise RuntimeError('Please install app on Xbox before running executable')
        
        self.ensure_home_screen(MAX_IDLE_TIME, sleep=0.5)
        dump_count = self.dump_count()

        begin = time.time()
        r = self.launch(args)
        self.wait_for_exit(MAX_IDLE_TIME)
        r.time_taken = time.time() - begin

        if self.dump_count() > dump_count:
            for dump in files_with_ext('dmp', self.dump_path()):
                if exe.stem in str(dump):
                    self.dump_file = dump
                    break
            raise RuntimeError(f'Detected crash dump for Xbox at path `{self.dump_file}`')
        
        self.copy_screenshots_to_host_pc(exe.parent)
        
        return r

    def kill(self, exe: Path):
        execute([
            str(XBOX_GDK / 'bin' / 'xbapp.exe'),
            'terminate',
        ])

    def crash_dump(self, exe: Path):
        if self.dump_file is None:
            print('Xbox - `self.dump_file` was not set in `self.run`, skipping dump analysis...')
            return

        r = execute([
            str(WINDOWS_KD),
            '-z',
            self.dump_file,
            '-y',
            str(XBOX_GDK_LATEST / 'gameKit' / 'symbols'),
            '-i',
            exe.parent,
            '-c',
            '!sym noisy;.lines -e;.reload /f;!analyze -v;qd'
        ])
        out = r.stdout_str()

        prefix = 'STACK_TEXT:'
        begin = out.find('STACK_TEXT:')
        end = -1
        if begin >= 0:
            begin += len(prefix)
            end = out.find("\n\n", begin)

        if begin == -1 or end == -1:
            print(f"Failed to find '{prefix}' output for `kd.exe` below:\nargs: {r.args}\noutput: `{out}`")
        else:
            print("Stack Trace:")
            print(out[begin:end])

    def output_dir(self):
        return Platform.XboxS.output_dir(self, Path(''))

    def dump_path(self) -> Path:
        return self.output_dir() / 'LocalDumps'

    def dump_count(self) -> int:
        dump_path = self.dump_path()
        # TODO: Do you need `dir` to read paths on Xbox?
        #  Seems like pathlib stuff should also work
        # get crash dumps from launching home
        if dump_path.exists():
            return len([x for x in list(dump_path.iterdir()) if '.exe' in str(x)]) - 1
        else:
            return 0

    def cleanup_shared_files(self):
        root = self.output_dir()
        for name in ['CompiledShaders', 'PipelineCaches', 'SDF', 'LocalDumps']:
            path = root / name
            shutil.rmtree(path, ignore_errors=True)
            path.mkdir(parents=True)

    def copy_dumps_to_host_pc(self):
        dst = Path('C:\\XboxOneCrashDumps')
        shutil.rmtree(dst, ignore_errors=True)
        dump_path = self.dump_path()
        shutil.copytree(dump_path, dst)
        shutil.rmtree(dump_path)
        dump_path.mkdir(exist_ok=True, parents=True)

    def copy_screenshots_to_host_pc(self, basePath: Path):
        screenshots_path = '\\\\'+self.get_ip()+"\SystemScratch\Screenshots"
        dst = basePath / "Screenshots"
        command = ["xcopy", screenshots_path, dst, "/s", "/e", "/Y", "/i"]
        subprocess.run(command, check=True)

    def ensure_home_screen(self, timeout: float, sleep: float = 0.5):
        ip = self.get_ip()
        home = self.get_home_package()
        xbapp = XBOX_GDK / 'bin' / 'xbapp.exe'
        end = time.time() + timeout
        while time.time() <= end:
            out = execute(f'{xbapp} query /X{ip} {home}').stdout_str()
            if 'running' in out:
                return
            execute(f'{xbapp} launch /X{ip} {home}')
            time.sleep(sleep)

        raise RuntimeError('Xbox did not go back to home before launching. Aborting test as it will fail.')

    def launch(self, args: str) -> ProcessResult:
        ip = self.get_ip()
        xbapp = XBOX_GDK / 'bin' / 'xbapp.exe'
        r = execute(f'{xbapp} launch /X{ip} {self.app} {args}', is_xbox=True)
        out = r.stdout_str()
        if 'successfully' not in out:
            raise RuntimeError(f'Failed to launch Xbox app `{self.app}`')
        return r

    def wait_for_exit(self, timeout: float, sleep: float = 0.5):
        ip = self.get_ip()
        xbapp = XBOX_GDK / 'bin' / 'xbapp.exe'
        end = time.time() + timeout
        lines = []
        while time.time() <= end or '0x8000000A' in lines:
            lines = execute(f'{xbapp} query /X{ip} {self.app}').stdout_str().splitlines()
            if lines and 'unknown' in lines[0]:
                return
            time.sleep(sleep)

        raise RuntimeError(f'Xbox app `{self.app}` did not exit after {timeout} seconds')

    def get_ip(self) -> str:
        if self.ip:
            return self.ip

        cmd = XBOX_GDK / 'bin' / 'xbconnect.exe'
        ip = execute([str(cmd), '/Q', '/S'], is_xbox=True).stdout_str().strip()
        if not ip:
            raise RuntimeError(f'There are no Xboxes connected to the host PC')
        
        # NOTE: This is the old implementation, above is the same?
        # output = execute(f"{cmd} /QG", is_xbox=True).stdout_str()
        # r = re.search('Connections at (.+?), ', output)
        # if not r:
        #     raise RuntimeError(f'There are no Xboxes connected to the host PC')

        # ip = r.group(1)
        # if "TITLE: Unreachable." in output:
        #     raise RuntimeError(f'Unable to connect to xbox at `{ip}`')

        self.ip = ip
        return self.ip

    def get_home_package(self) -> str:
        if self.home:
            return self.home

        ps = execute(str(XBOX_GDK / 'bin' / 'xbtlist.exe'), is_xbox=True).stdout_str()
        dash = 'Xbox.Dashboard' in ps
        if not dash:
            print(
                "WARNING: as of 'May 2020 GXDK' using DevHome in CI is "
                "known to be unstable (this can crash the devkit).\n"
                "Please set (in GDK Manager or web UI) "
                "'Settings/Preference/Default Home Experience' to 'Retail Home'."
            )
        r = execute([
            str(XBOX_GDK / 'bin' / 'xbapp.exe'),
            'list',
            '/includesystem'
        ])
        for line in r.stdout_str().splitlines():
            if dash and "Dashboard" in line and "Application" in line:
                print(line)
                self.home = line.strip()
                return self.home
            elif not dash and "DevHome" in line and "Application" in line:
                print(line)
                self.home = line.strip()
                return self.home

        raise RuntimeError('Failed to get Xbox home package')


class Android(Device):
    def __init__(self):
        self.device_id = ''
        self.name = ''
        self.package = ''
        self.pid = 0
        self.driver = None
        self.output = []
        self.isRecording = True

    def delete_scripts(self):
        execute('adb shell rm')

    def run(self, exe: Path, args: str) -> ProcessResult:
        from appium import webdriver
        from appium.options.common.base import AppiumOptions
        self.name = exe.stem
        self.package = f'com.forge.unittest.{self.name}'
        # On android we don't support `--no-auto-exit` nor do we clamp benchmark frame count,
        # so we can emulate `--no-auto-exit` with `-b 1000000000`
        optionalIntentArguments = ''
        if args != '':
            optionalIntentArguments = f'-e {args}' if args != '--no-auto-exit' else '-e -b 1000000000'

        start = time.time()
        interrupted = False
        print(f'Installing and launching {self.name}...')
        try:
            caps = {
                'platformName': 'Android',
                'automationName': 'uiautomator2',
                'deviceName': 'Android',
                'app': str(exe.absolute()),
                'allowTestPackages': True,
                'enforceAppInstall': True,
                # Some unsupported UTs instantly close (visbuf) which makes appium think they never started
                'appium:appWaitForLaunch': False,
                'appium:clearDeviceLogsOnStart': True,
                'appium:optionalIntentArguments': optionalIntentArguments,
                'language': 'en',
                'locale': 'US'
            }
            ops = AppiumOptions()
            ops.load_capabilities(caps)
            self.driver = webdriver.Remote('http://localhost:4723', options=ops)
            if self.isRecording == True:
                self.driver.start_recording_screen()

            self.wait(self.wait_launch, 'to open', timeout=60, poll_freq=5)
            print(f'{self.package} PID = {self.pid}')

            print(f'Waiting up to {MAX_IDLE_TIME} seconds for {self.package} to close...')
            self.wait(self.wait_exit_code, 'exit code to show up in logcat', timeout=MAX_IDLE_TIME)

            # print(f'Waiting for {self.package} to print the graceful exit message...')
            # self.wait(self.wait_exit_msg, 'to print the graceful exit message to logcat', timeout=10)

        except KeyboardInterrupt:
            interrupted = True

        finally:
            output_text = '\n'.join(x['message'] for x in self.output)
            if self.driver:
                out = exe.parent
                try:
                    if not interrupted:
                        print('Grabbing memleaks/applog files...')
                        self.pull_folder(f'/sdcard/Android/data/{self.package}.release/files', out)
                        logFilePath = self.get_log_path(exe)
                        if logFilePath.exists():
                            print(logFilePath.read_text())
                finally:
                    if not interrupted:
                        if self.isRecording == True:
                            print('Stopping data captures...')
                            video = self.driver.stop_recording_screen()
                            (out / f'{self.name}.mp4').write_bytes(base64.b64decode(video))

                        print('Saving logcat...')
                        self.output.extend(self.driver.get_log('logcat'))
                        (out / f'{self.name}.logcat').write_text(output_text)

                    print('Quitting driver...')
                    self.driver.lock()
                    self.driver.quit()

        return ProcessResult(start, CompletedProcess(
            args=[],
            returncode=0,
            # stdout=io.BytesIO(output_text.encode()),
            stdout=io.BytesIO(),
            stderr=io.BytesIO(),
        ))

    def wait_launch(self) -> bool:
        output = self.driver.get_log('logcat')
        self.output.extend(output)
        return self.find_pid(output) != 0

    def wait_exit_code(self) -> bool:
        output = self.driver.get_log('logcat')
        self.output.extend(output)
        return Android.find_success_exit_code(output, self.pid)

    def wait_exit_msg(self) -> bool:
        output = self.driver.get_log('logcat')
        self.output.extend(output)
        return Android.find_exit_msg(output)

    def find_pid(self, logcat: List[str]) -> int:
        # Find the ActivityManager Start Proc message, which contains the PID
        self.pid = 0
        pattern = re.compile(rf"ActivityManager: Start proc (\d+):{self.package}")
        for entry in logcat:
            msg = entry['message']
            result = re.search(pattern, msg)
            if result:
                self.pid = int(result.group(1))
        return self.pid

    @staticmethod
    def find_success_exit_code(logcat: List[str], pid: int) -> bool:
        # Find the process termination message from Zygote that has the app exit code
        base = f'Zygote  : Process {pid} exited'
        success = f'{base} cleanly (0)'

        for entry in logcat:
            msg = entry['message']
            if base in msg:
                if success in msg:
                    print(success)
                    return True  # Exit code 0

        # Didn't find the "Process exited" message in this set of logcat messages
        return False

    @staticmethod
    def find_exit_msg(logcat: List[str]) -> bool:
        success = "The-Forge: Success terminating application"
        for line in logcat:
            msg = line['message']
            if success in msg:
                return True

        # Didn't find "Success terminating application" in this set of logcat messages
        return False

    def pull_folder(self, src: Union[str, Path], dst: Union[str, Path]):
        zip64 = self.driver.pull_folder(src)
        data = io.BytesIO(base64.b64decode(zip64))
        zipfile.ZipFile(data).extractall(Path(dst).absolute())

    def wait(self, func: Callable[[], bool], timeout_msg: str, timeout: int, poll_freq: int = 1):
        from selenium.webdriver.support.ui import WebDriverWait
        w = WebDriverWait(self.driver, timeout=timeout, poll_frequency=poll_freq)
        # NOTE: We need a lambda here so that closures work correctly. It is done on purpose.
        w.until(lambda d: func(), f'Timed out after waiting {timeout} seconds for {self.package} {timeout_msg}')

    @staticmethod
    def get_log_path(exe: Path) -> Path:
        filename = exe.stem
        logFile = exe.parent / 'files' / f"{filename.replace('UT', '')}.log"
        return logFile

class IOS(Device):
    def __init__(self):
        self.device_id = None

    def run(self, exe: Path, args: str) -> ProcessResult:
        from appium import webdriver
        from appium.options.common.base import AppiumOptions

        bundle_id = IOS.get_bundle_id(exe)

        if self.device_id is None:
            lines = execute(['ios-deploy', '--detect', '--timeout', '1']).stdout_str().splitlines()
            for line in lines[1:]:
                if 'WIFI' not in line:
                    self.device_id = line.strip().split(' ')[2]
                    break
            else:
                msg = "\n".join(lines)
                raise RuntimeError(f'Failed to find suitable iOS device from output: \n{msg}')
            
        caps = {
			'automationName': 'XCUITest',
			'platformName': 'iOS',
            "udid": self.device_id,
            "bundleId": bundle_id,
            'app': str(exe.absolute()),
            'processArguments': {'args': args.split(), 'env': {'METAL_DEVICE_WRAPPER_TYPE': '1'}},
            "autoAcceptAlerts": "true",
		}
        ops = AppiumOptions()
        ops.load_capabilities(caps)
        driver = None
        try:
            driver = webdriver.Remote('http://localhost:4723', options=ops)
        except Exception as e:
            print(f"iOS Appium test exception: {e}")
        finally:
            now = time.time()
            end = now + MAX_IDLE_TIME
            if driver != None:
                while driver.query_app_state(bundle_id) >= 2 and time.time() < end:
                    time.sleep(0.1)
                if driver.query_app_state(bundle_id) >= 2:
                    driver.quit()

        # get the memory leak / log file path
        filename = exe.stem.split("_iOS")[0] 
        memleakFile = exe.parent / 'Documents' / f'{filename}.memleak'
        logFile = self.get_log_path(exe)
        
        if bundle_id != "":
            libPath = Path('./Library')
            if libPath.exists():
                shutil.rmtree(libPath)
            # Downloads log and prints it
            logDownloadCommand = ["ios-deploy","--bundle_id",bundle_id,"--download=/Documents","--to",str(exe.parent)]
            if self.device_id != "-1" and self.device_id != "":
                logDownloadCommand.append("--id")
                logDownloadCommand.append(self.device_id)
            logDownloaded = subprocess.run(logDownloadCommand).returncode
            if logDownloaded == 0:
                logStr = logFile.read_text()
                if logStr:
                    print(logStr)
            else:
                print("[Error] Log file could not be downloaded for:" + bundle_id)
            # detect memory leaks
            detect_memory_leaks(memleakFile)
            # uninstall bundle if bundle id was found
            command = ["ios-deploy","--uninstall_only","--bundle_id",bundle_id]
            subprocess.run(command)
        else:
            print("[Error] Bundle ID NOT found:" + bundle_id)

        return logStr

    @staticmethod
    def get_bundle_id(app: Path) -> str:
        path = app / 'Info.plist'
        if not path.exists():
            raise RuntimeError(f'Failed to find `{path}` required to parse IOS bundle ID')        
        plist = execute([
            'plutil',
            '-convert',
            'json',
            '-o',
            '-',
            '--',
            str(path),
        ]).stdout_json()
        return plist['CFBundleIdentifier']
    
    @staticmethod
    def get_log_path(exe: Path) -> Path:
        filename = exe.stem.split("_iOS")[0]
        logFile = exe.parent / 'Documents' / f'{filename}.log'
        return logFile

class Quest(Android):

    class QuestProperty(object):
        def __init__(self, name: str, value: str):
            self.name = name
            self.value = value

    DEVICE_PIN = 1234
    def __init__(self, platform: Platform):
        assert platform.is_console(), 'Quest must be of platform type console'
        self.platform = platform
        self.device_arg = None
        devices_res = self.runAdbCmd("devices -l")
        for line in devices_res.stdout_str().splitlines():
            if "Quest_2" in line:
                device_id = line.split(' ')[0]
                self.device_arg = f'-s {device_id}'
        
        assert (self.device_arg is not None), \
            'Unable to get Quest device ID from ADB. Verify that Quest is connected'

    def setup(self):
        print(f" -- Setup Quest for testing --")
        print(f"Set properties required for testing")
        properties_for_testing = [
            Quest.QuestProperty("disable_gaurdian", "true"),
            Quest.QuestProperty("disable_dialogs", "true"),
            Quest.QuestProperty("disable_autosleep", "true")
        ]
        self.setProperties(properties_for_testing)

        print(f"Trigger the proximity sensor to enable display")
        self.runAdbShell("am broadcast -a com.oculus.vrpowermanager.prox_close")

    def cleanup(self):
        print(f" -- Cleanup Quest after testing --")
        print(f"Reset properties to avoid screen burn and save battery life")
        properties_for_testing = [
            Quest.QuestProperty("disable_gaurdian", "false"),
            Quest.QuestProperty("disable_dialogs", "false"),
            Quest.QuestProperty("disable_autosleep", "false")
        ]
        self.setProperties(properties_for_testing)

        print(f"Trigger off the proximity sensor to disable display")
        self.runAdbShell("am broadcast -a com.oculus.vrpowermanager.prox_far")

    def setProperties(self, properties: List[QuestProperty]) -> None:
        setPropCmd = "content call --uri content://com.oculus.rc --method SET_PROPERTY "
        for property in properties:
            setPropCmd += f"--extra \'{property.name}:b:{property.value}\' "
        setPropCmd += f"--extra \'PIN:s:{Quest.DEVICE_PIN}\' "

        self.runAdbShell(self, setPropCmd)

    def setup_test(self, is_sanitizer: bool):
        self.runAdbCmd("logcat -c")

    def runAdbShell(self, command: str) -> str:
        shell_cmd = f'adb {self.device_arg} shell {command}'
        result = execute(shell_cmd)
        if result.code == 0:
            return result.stdout
        else:
            return ''

    def runAdbCmd(self, command: str) -> str:
        adb_cmd = f'adb {self.device_arg} {command}'
        result = execute(adb_cmd)
        if result.code == 0:
            return result.stdout
        else:
            return ''

def format_time(t: float) -> str:
    return time.strftime("%H:%M:%S", time.gmtime(t))


def detect_memory_leaks(path: Path) -> bool:
    if not path.exists():
        return False

    contents = path.read_text()
    # try to match the number of leaks. if this doesn't match a valid ressult then no leaks were detected.
    match = re.findall(r"^(\d+)\s+memory leak+(s)? found:$", contents, re.MULTILINE | re.IGNORECASE)
    if len(match) > 0:
        # find all text with ----- that separates the different memleaks sections
        r = list(re.finditer(r"(----*.*?)$", contents, re.MULTILINE | re.IGNORECASE))
        print("Detected the following leaks")
        # try to print only section containing the source of leaks
        if len(r) > 3:
            print(contents[r[2].start(0):r[3].end(0)])
        else:
            # if failed to get correct section then print whole file
            print(contents)
        return True

    print("No Leaks detected.")
    return False


def files_with_ext(
    ext: str,
    in_dir: Path,
    max_depth: int = -1,
) -> List[Path]:
    paths = []
    if ext:
        ext = f'.{ext}' if '.' not in ext else ext

    for root, dirs, files in os.walk(in_dir):
        root = Path(root)
        to_search = files + dirs
        for file in to_search:
            path = root / file
            if path.suffix == ext:
                paths.append(path)

    if max_depth >= 0:
        filtered = []
        for path in paths:
            rel = path.relative_to(in_dir)
            if len(rel.parts) <= max_depth + 1:
                filtered.append(path)
        return filtered

    return paths


def execute(
    command: Union[str, PathLike, List[Union[str, PathLike]]],
    wait: bool = True,
    timeout: Optional[float] = None,
    capture: bool = True,
    quiet: bool = False,
    check: bool = True,
    cwd: Optional[Union[str, Path]] = None,
    # NOTE: Boolean flags for each platform like this is a bad idea but this one is justified
    is_xbox: bool = False,
) -> Union[Popen, ProcessResult]:
    if timeout:
        label = ' Timed'
    else:
        label = ''

    if quiet:
        extra = ' with no output'
    else:
        extra = ''

    cmd_str = ' '.join(str(x) for x in command) if isinstance(command, list) else command
    print(f'Executing{label} command{extra}: `{cmd_str}`')

    stdout, stderr = None, None
    if capture or quiet:
        stdout = subprocess.PIPE if capture else subprocess.DEVNULL
        stderr = subprocess.PIPE if capture else subprocess.DEVNULL

    start_time = time.time()
    child = Popen(
        command,
        stdout=stdout,
        stderr=stderr,
        cwd=cwd,
        # NOTE: For some reason the Xbox commands require stdin=PIPE 
        # This is done automatically by subprocess.run/subprocess.check_output,
        # but since we don't use those we need to do it manually. Oh Microsoft...
        stdin=subprocess.PIPE if is_xbox else None
    )
    if not wait:
        return child

    # To see why this is implemented like this, see `subprocess.call` implementation
    with child as p:
        try:
            stdin = b'' if is_xbox else None
            stdout, stderr = p.communicate(stdin, timeout=timeout)
        except subprocess.TimeoutExpired as e:
            print(f'Failed Executing{label} command{extra}: `{cmd_str}`')
            print(f'{e}')
            print('App hanged and was forcibly closed.')
            p.kill()
            raise e
        except Exception as e:
            print(f'Failed Executing{label} command{extra}: `{cmd_str}`')
            print(f'{e}')
            p.kill()
            raise e
        
        ret = p.poll()
        if ret != 0:
            msg = f'Failed Executing{label} command{extra} - returned exit code {ret}: `{cmd_str}`'
            if check:
                raise RuntimeError(msg)
            else:
                print(msg)

    return ProcessResult(start_time, CompletedProcess(
        command,
        ret,
        stdout,
        stderr,
    ))


def check_test(
    r: ProcessResult,
    platform: Platform,
    is_sanitizer: bool = False,
):
    if not is_sanitizer:
        return True

    check_ub_error = platform == Platform.MacOS or platform == Platform.Switch

    # Sanitizer errors on iOS crash the program but don't output the error.
    # This checks that a runtime error is due to a sanitizer error and manually
    # outputs the sanitizer error type and call stack.
    if r.code != 0 and platform == Platform.IOS:
        out = r.stderr_str()
        sanitizer_type = re.search("(AddressSanitizer|UndefinedBehavior)", out)
        if sanitizer_type:  # error due to sanitizer
            stop_reason = re.search("stop reason = .*", out)
            call_stack = re.findall("frame #\d+: 0x\w+ .*", out)
            print(sanitizer_type.group(0) + " Error")
            print(stop_reason.group(0))
            count = 0
            for stack_frame in call_stack:
                if "frame #" + str(count) in stack_frame:
                    print("\t" + stack_frame)
                    count += 1
            return False

    # UB errors on macOS and Switch only output a runtime error message, but test still passes.
    # This forces it to fail.
    elif r.code == 0 and check_ub_error:
        sanitizer_error_pattern = re.compile("(\s.* runtime error: .*\s)")
        for out in [r.stdout_str(), r.stderr_str()]:
            match = sanitizer_error_pattern.search(out)
            if match:
                err = match.group(1)
                print("===============")
                print("SANITIZER ERROR")
                print(err.strip())
                print("===============")
                return False

    return True


def run_tests(
    tests: List[Test],
    print_benches: bool = True,
) -> TestResults:
    gpu = ''
    successes = []
    failures = []
    benches = []
    begin = time.time()
    for test in tests:
        test_begin = time.time()
        try:
            test.run()
            # Rather than re-designing the test system for the AssetPipeline test,
            # we can just add a few lines here and carry on with our day
            if isinstance(test, TestAssetPipeline):
                successes.extend(test.successes)
                failures.extend(test.failures)
            else:
                successes.append(TestResult(test.name(), gpu, 'success', test_begin))
        except Exception as e:
            print(f'FAILED TESTING {test.name()} - `{test.exe}`')
            failures.append(TestResult(test.name(), gpu, str(e), test_begin))
            continue

        bench = test.bench_result()
        if bench is not None:
            benches.append(bench)
            if print_benches:
                print(bench.data)

    return TestResults(successes, failures, benches, begin)


def test_all(
    platform: Platform,
    project: Project,
    subprojects: Optional[str] = None,
    config: Optional[str] = None,
    n_frames: int = 1024,
    test_asset_pipeline: bool = True,
    test_examples: bool = True,
    test_reload_server: bool = True,
    print_logs: bool = True,
    print_benches: bool = True,
    device_id: str = '',
) -> int:
    if not test_asset_pipeline and not test_examples and not test_reload_server:
        print('Did not select any tests to run')
        return 1

    is_sanitizer = False
    if is_sanitizer and config is None:
        config = 'Debug'
    if is_sanitizer and subprojects is None:
        # NOTE: Filters can also be a partial match, so we exclude numbers
        subprojects = '|'.join([
            'MaterialPlayground',
            'LightShadowPlayground',
            'AlgorithmsAndContainers',
            'Visibility_Buffer',
            'Aura',
            'Ephemeris',
            'RTGI'
        ])

    tests = []
    exes = project.exes(platform, config, subprojects)
    if config is not None:
        if config != 'Debug' and config != 'Release':
            print(f'config must be `Debug` or `Release`, got `{config}`')
            return 1
        exes = [exe for exe in exes if config in str(exe)]

    if not exes and not test_asset_pipeline:
        print(f'Could not find any executables for `{platform}` | `{project}`, was it built before testing?')
        return 1

    device = platform.device()
    if device_id and (isinstance(device, IOS) or isinstance(device, Android)):
        device.device_id = device_id

    if test_asset_pipeline:
        tests.append(TestAssetPipeline(
            platform,
            copy_skybox_textures=False,
            copy_cooked_stormtrooper=False,
            verify_asset_pipeline_output=True,
        ))

    if test_examples:
        for exe in exes:
            tests.append(TestExample(
                platform,
                exe,
                n_frames=n_frames,
                is_sanitizer=is_sanitizer,
                print_logs=print_logs,
                device=device,
            ))

    if test_reload_server:
        tests.append(TestReloadServer(
            platform,
            exes[0],
            device=device,
        ))

    try:
        device.setup()
    except Exception as e:
        print(f'`{device.__class__.__name__}` device setup failed: {e}')
        return 1

    results = run_tests(
        tests,
        print_benches=print_benches,
    )
    results.print()

    try:
        device.cleanup()
    except Exception as e:
        print(f'`{device.__class__.__name__}` device cleanup failed: {e}')

    if n_frames > 0:
        bench_path = Path(f'{platform}.Benchmarks.results')
        bench_path.unlink(missing_ok=True)
        bench_path.write_text(json.dumps({b.name: b.data for b in results.benches}, indent=4))

    if results.failures:
        return 1
    else:
        return 0


def cleanup(*a):
    print('Interrupted with CTRL-C, quitting...')
    # TODO: Kill all processes?
    print('Bye!')


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser()
    parser.add_argument(
        '--platform',
        default='PC',
        help='Platform selection (default: PC)'
    )
    parser.add_argument(
        '--project',
        default='All',
        help='Project selection (default: All)'
    )
    parser.add_argument(
        '--filter',
        help='Subproject filter (default: None - run all subprojects)'
    )
    parser.add_argument(
        '--config',
        help='Debug/Release selection (default: Both)'
    )
    parser.add_argument(
        '--asset-pipeline',
        action='store_true',
        help='Test asset pipeline'
    )
    parser.add_argument(
        '--examples',
        action='store_true',
        help='Test example applications for selected projects'
    )
    parser.add_argument(
        '--reload-server',
        action='store_true',
        help='Test ReloadServer for selected projects'
    )
    parser.add_argument(
        '--quiet',
        action='store_true',
        help='Do not print logs or benchmark results'
    )
    parser.add_argument(
        '--timeout',
        type=int,
        default=45,
        help='Specify timeout, in seconds, before app is killed when testing (default: 45 secs)'
    )
    parser.add_argument(
        '--benchmark',
        type=int,
        default=0,
        help='Specify number of frames to benchmark:'
             '\n\t-1      - run forever'
             '\n\t0       - run until test is finished'
             '\n\tX>=1    - run for X frames'
    )
    parser.add_argument(
        '--device-id',
        type=str,
        default='',
        help='Use a specific iOS/Android device. Id taken from `ios-deploy --detect` and `adb devices`.'
    )
    return parser.parse_args()


def main() -> int:
    global MAX_IDLE_TIME, ANDROID_QUIT_EVENT

    args = parse_args()

    if args.platform == 'PC':
        import platform as pt
        if WIN32:
            platform = Platform.Win10
        elif pt.system() == 'Darwin':
            platform = Platform.MacOS
        else:
            platform = Platform.Linux
    else:
        platform = Platform(args.platform)

    if args.project == 'All':
        args.projects = Project.all()
    elif '|' in args.project:
        args.projects = [Project(x) for x in args.project.split('|')]
    else:
        args.projects = [Project(args.project)]

    MAX_IDLE_TIME = args.timeout
    
    # Appium doesn't interact well with a custom CTRL-C handler
    if platform != Platform.Android and platform != platform.IOS:
        signal.signal(signal.SIGINT, cleanup)

    # cd to `The-Forge` on Jenkins
    cur_dir = None
    if Path.cwd().name != 'The-Forge':
        cur_dir = Path.cwd()
        os.chdir('The-Forge')

    if args.asset_pipeline:
        args.projects = [Project('UnitTests')]

    for i, project in enumerate(args.projects):
        if test_all(
            platform=platform,
            project=project,
            subprojects=args.filter,
            config=args.config,
            n_frames=args.benchmark,
            test_asset_pipeline=args.asset_pipeline and i == 0,
            test_examples=args.examples,
            test_reload_server=args.reload_server,
            print_logs=not args.quiet,
            print_benches=not args.quiet,
            device_id=args.device_id,
        ):
            return 1

    if cur_dir is not None:
        os.chdir(cur_dir)

    return 0


if __name__ == '__main__':
    sys.exit(main())
