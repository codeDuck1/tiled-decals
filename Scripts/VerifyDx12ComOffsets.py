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

from pathlib import Path
from typing import Dict, List

StructDefs = Dict[str, Dict[str, str]]

def parse_dx_types(path: Path, struct_start: str, struct_end: str, api_macro: str) -> StructDefs:
    text = path.read_text()  
    inside_struct = False
    struct_name = ''
    struct_defs = {}
    struct_size = {}
    offset = 0
    for line in text.splitlines():
        line = line.strip()
        if line.startswith(struct_start) and line.endswith(struct_end):
            inside_struct = True
            struct_name = line[len(struct_start):].strip()
            if struct_name not in struct_defs:
                struct_defs[struct_name] = {}

        elif inside_struct and line.startswith('};'):
            inside_struct = False
            struct_size[struct_name] = offset
            offset = 0        
        
        elif inside_struct and struct_end in line:
            child_name = line.strip().split()[0]
            offset = struct_size.get(child_name, 0)
            # struct_defs[struct_name].update(struct_defs.get(child_name, {}))

        elif inside_struct:
            api = f'({api_macro}* '
            api2 = f'({api_macro} *'
            if api in line or api2 in line:
                func_start = line.find(api) + len(api)
                func_end = line.rfind(')(')
                func_name = line[func_start:func_end].strip()
                if func_name not in struct_defs[struct_name]:
                    struct_defs[struct_name][func_name] = offset
                    offset += 8

    # for name, funcs in struct_defs.items():
    #     print(name)
    #     for func, offset in funcs.items():
    #         print(f'    {func} = {offset}')
    return struct_defs


def parse_xbox(path: Path) -> StructDefs:
    struct_defs = parse_dx_types(path, 'struct ', '_Function_Table', 'D3DAPI')
    
    # from valid_offsets import XBOX_OFFSETS
    # invalid_count = 0
    # for struct_name, func, offset in XBOX_OFFSETS:
    #     calc_offset = struct_defs[struct_name][func]
    #     if offset != calc_offset:
    #         invalid_count += 1
    #         print(f'XBOX {struct_name}.{func} offset invalid - calculated = {calc_offset}, real = {offset}')
    # if invalid_count:
    #     print(f'XBOX - {invalid_count} invalid offsets')

    return struct_defs


def parse_pc(path: Path) -> StructDefs:
    struct_defs = parse_dx_types(path, 'typedef struct ', 'Vtbl', 'STDMETHODCALLTYPE')
    
    # from valid_offsets import PC_OFFSETS
    # invalid_count = 0
    # for struct_name, func, offset in PC_OFFSETS:
    #     calc_offset = struct_defs[struct_name][func]
    #     if offset != calc_offset:
    #         invalid_count += 1
    #         print(f'PC   {struct_name}.{func} offset invalid\n\treal = {offset}, calculated = {calc_offset}')
    # if invalid_count:
    #     print(f'PC   - {invalid_count} invalid offsets')
    
    return struct_defs


def validate_offsets_equal(pc: StructDefs, xbox: StructDefs, paths: List[Path]):
    shared_func_count = 0
    total_count = 0
    mismatches = []
    for pc_struct_name, pc_offsets in pc.items():
        struct_name = pc_struct_name.replace('Vtbl', '')
        xbox_struct_name = struct_name[1:] + '_Function_Table'
        if xbox_struct_name in xbox:
            xbox_offsets = xbox[xbox_struct_name]
            for pc_func, pc_offset in pc_offsets.items():
                if pc_func in xbox_offsets:
                    shared_func_count += 1
                    xbox_offset = xbox_offsets[pc_func]
                    if pc_offset != xbox_offset:
                        total_count += 1
                        mismatches.append((struct_name, pc_func))
                        # print(f'Offset mismatch `{struct_name}.{pc_func}` (pc={pc_offset}, xbox={xbox_offset})')
    # if total_count:
    #     print(f'Total {total_count}/{shared_func_count} mismatching offsets')


    import re
    ambiguous_funcs = set()
    for struct_name, offsets in xbox.items():
        for func in offsets:
            shared_count = 0
            for other_struct_name, other_offsets in xbox.items():
                if other_struct_name != struct_name and func in other_offsets:
                    shared_count += 1
                    break
            if shared_count:
                ambiguous_funcs.add(func)
    
    for path in paths:
        text = path.read_text()
        lines = text.splitlines()
        invalid_use_count = 0
        for struct_name, func in mismatches:
            if struct_name == 'ID3D12CommandQueue' and func == 'GetDesc':
                continue  # this function is never used

            pattern = re.compile(rf'COM_CALL\([ \n\r\t]*{func}')
            for result in re.finditer(pattern, text):            
                lineno = 1 + text[:result.span()[0]].count('\n')
                if func in ambiguous_funcs:
                    print(f'{path}:{lineno} - Skipping ambigious function call `{struct_name}.{func}` - requires parsing types to know if its invalid')
                else:
                    invalid_use_count += 1
                    print(f'{path}:{lineno} - Using function with mismatching offset `{struct_name}.{func}`')
                    for i in range(lineno,lineno+2):
                        print(lines[i-1])

    if invalid_use_count:
        return 1
    else:
        return 0


def gen_print_offsets_func(name: str, struct_defs: StructDefs):
    print(f'void {name}(){{')
    for struct_name in struct_defs:
        for func_name in struct_defs[struct_name]:
            print(f'    LOGF(eINFO, "{struct_name}.{func_name} = %zu", offsetof({struct_name}, {func_name}));')
    print('}')


def main():
    import os
    forge_root = Path(__file__).absolute().parent.parent
    try:
        xbox_gdk_root = Path(os.environ['GameDk'])
    except KeyError:
        print(f'Xbox GDK environment variable `GXDK` required to find the xbox dx12 headers is missing')
        exit(1)

    versions = [p.name for p in xbox_gdk_root.iterdir() if p.name.isnumeric()]
    if not versions:
        print(f'Xbox GDK path `{xbox_gdk_root}` does not have any GDK versions folders inside, check that the GDK is installed correctly')
        exit(1)
    latest_version = sorted(versions)[-1]
    xbox_gxdk_root = xbox_gdk_root / latest_version / 'GXDK'

    dx12_pc_header = forge_root / 'Common_3/Graphics/ThirdParty/OpenSource/Direct3d12Agility/include/d3d12.h'
    dx12_xbox_header = xbox_gxdk_root / 'gameKit/Include/Scarlett/d3d12_xs.h'
    sources = [
        forge_root / 'Common_3/Graphics/Direct3D12/Direct3D12.c',
        forge_root / 'Common_3/Graphics/Direct3D12/Direct3D12Raytracing.c',
    ]
    pc = parse_pc(dx12_pc_header)
    xbox = parse_xbox(dx12_xbox_header)
    exit(validate_offsets_equal(pc, xbox, sources))


if __name__ == '__main__':
    main()
