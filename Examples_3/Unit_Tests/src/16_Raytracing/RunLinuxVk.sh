#!/bin/sh

python3 -u ../../../../PyBuild.py --defines --memtracking --printbuildoutput --runstep "AddTestingPreProcessor"

codelite-make -w "../../UbuntuCodelite/UbuntuUnitTests.workspace" -p 16_Raytracing -c Release -e

mkdir -p "LinuxVkBenchmarks"
VK_LAYER_PATH=../../../../Common_3/Graphics/ThirdParty/OpenSource/VulkanSDK/bin/Linux/
LD_LIBRARY_PATH=../../../../Common_3/Graphics/ThirdParty/OpenSource/VulkanSDK/bin/Linux/:$LD_LIBRARY_PATH

../../UbuntuCodelite/16_Raytracing/Release/16_Raytracing -b 512 -o "../../../src/16_Raytracing/LinuxVkBenchmarks/"

python3 -u ../../../../PyBuild.py --defines --memtracking --printbuildoutput --runstep "RemoveTestingPreProcessor"

