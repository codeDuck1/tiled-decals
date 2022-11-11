@echo off
REM Change active working directory in case we run script for outside of TheForge
cd /D "%~dp0"

git submodule sync --recursive || EXIT /b 1

echo Syncing submodules
git submodule update --init --recursive --remote "Examples_3"
git submodule update --init --recursive --remote "Art"
git submodule update --init --recursive --remote "Documents"
git submodule update --init --recursive --remote "Jenkins"
git submodule update --init --recursive --remote "Middleware_3/PixelPuzzle"
git submodule update --init --recursive --remote "PS4"
git submodule update --init --recursive --remote "Switch"
git submodule update --init --recursive --remote "Xbox"
git submodule update --init --recursive --remote "Prospero"
git submodule update --init --recursive --remote "Common_3/Graphics/ThirdParty/PrivateNvidia"
git submodule update --init --recursive --remote "Common_3/OS/ThirdParty/OpenSource/ovr_sdk_mobile"

exit /b 0
