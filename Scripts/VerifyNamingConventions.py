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

import subprocess
from pathlib import Path
from typing import List, Set, Optional

RECURSION_LIMIT = 100
THE_FORGE_ROOT = Path(__file__).absolute().parent.parent

# Python's `str.capitalize()` makes the rest of the word lowercase, which we don't want
def capitalize(s: str) -> str:
    return s[0:1].capitalize() + s[1:]


def validate_no_spaces(path: Path, kind: str) -> bool:
    if ' ' in str(path):
        correct = str(path).replace(' ', '_')
        print(f'ERROR: {kind} `{path}` contains a space which is not allowed - it should be `{correct}`')
        return False
    return True


def validate_pascal_case(path: Path, kind: str, allow_underscore: bool = True, ignore_library: bool = True) -> bool:
    if not validate_no_spaces(path, kind):
        return False
    
    # Ignore lowercase-only filenames (i.e. libraries like `imgui_user.h`) 
    if ignore_library and path.name == path.name.lower():
        return True
    
    # Ignore filenames with apple-platform prefixes (since they have a specific spelling)
    if not (path.name.startswith('iOS') or path.name.startswith('macOS')):
        if '_' in path.name:
            if allow_underscore:
                parts = path.name.split('_')
                correct = '_'.join(capitalize(p) for p in parts)
                if path.name != correct:
                    print(f'ERROR: {kind} `{path}` is not correctly capitalized - it should be `{correct}`')
                    return False
            else:
                print(f'ERROR: {kind} `{path}` has an underscore which is not allowed')
                return False
        else:
            if path.name != capitalize(path.name):
                print(f'ERROR: {kind} `{path}` is not correctly capitalized - it should be `{capitalize(path.name)}`')
                return False
                
    return True


def validate_file_name(path: Path) -> bool:
    parent = str(path.parent)
    if 'ThirdParty' in parent or 'OpenSource' in parent or 'Tools' in parent or 'BuiltinShaders' in parent or 'Debug' in parent or 'Release' in parent:
        return True
        
    name_lowercase = path.name.lower()
    if name_lowercase.endswith('.srt.h'):        
        if not validate_no_spaces(path, 'SrtHeader'):
            return False
    
    elif name_lowercase.endswith('shaders.list'):        
        if not validate_no_spaces(path, 'ShaderList'):
            return False
        
        if path.name.count('.') > 1:
            print(f'ERROR: ShaderList `{path}` is invalid - shader list files can only have one extension')
            return False

        if not path.name.endswith('Shaders.list'):
            print(f'ERROR: ShaderList `{path}` is not correctly capitalized - it must end with `Shaders.list`')
            return False

        if path.name != capitalize(path.name):
            print(f'ERROR: ShaderList `{path}` is not correctly capitalized - it should be `{capitalize(path.name)}`')
            return False
    
    elif name_lowercase.endswith('.h') or name_lowercase.endswith('.hpp'):
        if not validate_pascal_case(path, 'Header'):
            return False

    elif name_lowercase.endswith('.c') or name_lowercase.endswith('.cpp') or name_lowercase.endswith('.cc') or name_lowercase.endswith('.m') or name_lowercase.endswith('.mm'):
        if not validate_pascal_case(path, 'Source'):
            return False

    elif name_lowercase.endswith('.fsl') or name_lowercase.endswith('.glsl') or name_lowercase.endswith('.hlsl') or name_lowercase.endswith('.pssl') or name_lowercase.endswith('.metal') \
         or name_lowercase.endswith('.comp') or name_lowercase.endswith('.vert') or name_lowercase.endswith('.frag') or name_lowercase.endswith('.geom'):
        if not validate_pascal_case(path, 'Shader', ignore_library=False):
            return False

    return True


def validate_directory_name(path: Path) -> bool:
    return validate_no_spaces(path, 'Directory')


def get_all_files(root: Path) -> List[Path]:
    output = subprocess.check_output(['git', 'ls-files'], cwd=root)
    lines = output.decode().splitlines()
    return [Path(x) for x in lines if x]


def validate_file_names_recursive(root: Path, invalid: Optional[Set[Path]] = None, depth: int = 0) -> Set[Path]:
    if depth >= RECURSION_LIMIT:
        print(f'ERROR: Reached recursion limit of {RECURSION_LIMIT} with path `{root}`')
        return
    invalid = invalid or set()
    for path in get_all_files(root):
        child = root / path
        if path == Path('.'):
            continue
        
        if child.is_file():
            if child.parent not in invalid:
                if not validate_directory_name(child.parent):
                    invalid.add(child.parent)
            if not validate_file_name(child):
                invalid.add(child)
        elif child.is_dir():
            if child not in invalid:
                if not validate_directory_name(child):
                    invalid.add(child)
            validate_file_names_recursive(child, invalid, depth + 1)
    return invalid


def main():
    if validate_file_names_recursive(THE_FORGE_ROOT):
        exit(1)


if __name__ == '__main__':
    main()
