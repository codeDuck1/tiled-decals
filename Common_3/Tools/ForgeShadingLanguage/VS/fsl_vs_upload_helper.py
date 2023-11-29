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

import sys
import os
from pathlib import Path

if __name__ == '__main__':
    server_dir = Path(__file__).parent.parent / 'server'
    sys.path.append(os.path.sep.join(str(server_dir).split(os.path.sep)))
    from upload import upload_main

    assert len(sys.argv) == 6, sys.argv
    _, binary_dst, address, port, platform, enabled = sys.argv

    try:
        upload_main(
            address,
            int(port or '6543'),
            Path(binary_dst),
            platform,
            enabled != 'false'
        )
        sys.exit(0)
    except Exception as e:
        print(str(e))
        sys.exit(1)
