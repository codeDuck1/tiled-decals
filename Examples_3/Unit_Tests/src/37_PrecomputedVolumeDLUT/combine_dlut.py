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


from PIL import Image, ImageOps

dlut0 = Image.open('dlut_0.png').split()
dlut90 = Image.open('dlut_90.png').split()
dlut180 = Image.open('dlut_180.png').split()
dlut270 = Image.open('dlut_270.png').split()

zero = Image.new('RGB', dlut0[0].size).split()[0]

dlut0 = Image.composite(dlut0[0], zero, dlut0[3])
dlut90 = Image.composite(dlut90[0], zero, dlut90[3])
dlut180 = Image.composite(dlut180[0], zero, dlut180[3])
dlut270 = Image.composite(dlut270[0], zero, dlut270[3])

dlut = Image.merge('RGBA', (dlut0, dlut90, dlut180, dlut270))
dlut.save('dlut.png')
